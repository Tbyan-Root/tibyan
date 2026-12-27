/* ---- شبكة: عميل HTTP كامل، وخادم TLS، فوق OpenSSL الجاهز ----
   القاعدة نفسها المتبعة مع SQLite وtesseract: لا نعيد كتابة TLS، ولا نفترض
   حزمة تطوير. OpenSSL ٣ موجود في النظام وقت التشغيل وحده (libssl.so.3
   وlibcrypto.so.3) بلا هيدرات، فنصرّح بالدوال التي نستعملها وحدها.
   وما فوق TLS — بناء الطلب، تحليل الرد، فك chunked، وفك gzip — مكتوب هنا
   صراحة، فلا مكتبة HTTP في طبقة اللغة.

   وحين لا يكون OpenSSL مثبتًا على جهاز البناء يُبنى البرنامج بـTBN_NO_TLS:
   يبقى http يعمل، ويعطي https خطأً عربيًا يشرح التثبيت بدل رسالة مترجم غامضة. */

#ifdef _WIN32
#define strcasecmp _stricmp
#define strncasecmp _strnicmp
#else
#include <fcntl.h>
#include <errno.h>
#include <sys/time.h>
#include <strings.h>
#endif

/* TLS يحتاج OpenSSL. وعلى ويندوز، أو في بناء بلا OpenSSL، تُستبدل دوال TLS
   بأخطاء عربية واضحة ويبقى http يعمل. */
#if defined(_WIN32) || defined(TBN_NO_TLS)
#define TBN_TLS_OFF 1
#endif

/* ---------- OpenSSL: تصريح الدوال التي نستعملها فقط ---------- */
#ifndef TBN_TLS_OFF
typedef struct ssl_ctx_st SSL_CTX;
typedef struct ssl_st SSL;
typedef struct ssl_method_st SSL_METHOD;
typedef struct x509_verify_param_st X509_VERIFY_PARAM;
const SSL_METHOD *TLS_client_method(void);
const SSL_METHOD *TLS_server_method(void);
SSL_CTX *SSL_CTX_new(const SSL_METHOD *method);
void SSL_CTX_free(SSL_CTX *ctx);
int SSL_CTX_set_default_verify_paths(SSL_CTX *ctx);
void SSL_CTX_set_verify(SSL_CTX *ctx, int mode, int (*callback)(int, void *));
int SSL_CTX_use_certificate_file(SSL_CTX *ctx, const char *file, int type);
int SSL_CTX_use_PrivateKey_file(SSL_CTX *ctx, const char *file, int type);
int SSL_CTX_check_private_key(const SSL_CTX *ctx);
int SSL_CTX_load_verify_locations(SSL_CTX *ctx, const char *ca_file, const char *ca_dir);
SSL *SSL_new(SSL_CTX *ctx);
void SSL_free(SSL *ssl);
int SSL_set_fd(SSL *ssl, int fd);
long SSL_ctrl(SSL *ssl, int cmd, long larg, void *parg);
int SSL_connect(SSL *ssl);
int SSL_accept(SSL *ssl);
int SSL_write(SSL *ssl, const void *buf, int num);
int SSL_read(SSL *ssl, void *buf, int num);
int SSL_shutdown(SSL *ssl);
long SSL_get_verify_result(const SSL *ssl);
int SSL_get_error(const SSL *ssl, int ret);
X509_VERIFY_PARAM *SSL_get0_param(SSL *ssl);
int X509_VERIFY_PARAM_set1_host(X509_VERIFY_PARAM *param, const char *name, size_t namelen);
int X509_VERIFY_PARAM_set1_ip_asc(X509_VERIFY_PARAM *param, const char *ip);
void ERR_print_errors_fp(FILE *fp);

#define TBN_SSL_VERIFY_PEER 1
#define TBN_SSL_FILETYPE_PEM 1
#define TBN_SSL_CTRL_SET_TLSEXT_HOSTNAME 55
#define TBN_SSL_ERROR_WANT_READ 2
#define TBN_SSL_ERROR_WANT_WRITE 3
#define TBN_SSL_ERROR_SYSCALL 5
#endif

/* ---------- zlib: فك gzip، بنفس الأسلوب بلا هيدرات ----------
   الحرس TBN_ZLIB_DECLARED مشترك مع runtime_pdf.c: الملفان يُدمجان في وحدة
   ترجمة واحدة، فتصريح zlib مرة واحدة يكفي، وتصريحان يتعارضان. */
#ifndef TBN_NO_ZLIB
#ifndef TBN_ZLIB_DECLARED
#define TBN_ZLIB_DECLARED
typedef unsigned char tbn_zbyte;
typedef unsigned int tbn_zuint;
typedef unsigned long tbn_zulong;
typedef struct {
    const tbn_zbyte *next_in; tbn_zuint avail_in; tbn_zulong total_in;
    tbn_zbyte *next_out; tbn_zuint avail_out; tbn_zulong total_out;
    const char *msg; void *state;
    void *(*zalloc)(void *, tbn_zuint, tbn_zuint);
    void (*zfree)(void *, void *);
    void *opaque;
    int data_type; tbn_zulong adler; tbn_zulong reserved;
} tbn_zstream;
const char *zlibVersion(void);
int inflateInit2_(tbn_zstream *strm, int window_bits, const char *version, int stream_size);
int inflate(tbn_zstream *strm, int flush);
int inflateEnd(tbn_zstream *strm);
#define TBN_Z_OK 0
#define TBN_Z_STREAM_END 1
#define TBN_Z_BUF_ERROR (-5)
#endif
#endif

/* ---------- مخزن بايتات ينمو ---------- */
typedef struct { char *p; size_t len, cap; } TbnBuf;
static TBN_UNUSED void tbn_buf_init(TbnBuf *b) { b->p = NULL; b->len = 0; b->cap = 0; }
static TBN_UNUSED void tbn_buf_reserve(TbnBuf *b, size_t extra) {
    if (b->len + extra + 1 <= b->cap) return;
    size_t cap = b->cap ? b->cap : 512;
    while (cap < b->len + extra + 1) cap *= 2;
    b->p = (char *)tbn_xrealloc(b->p, cap);
    b->cap = cap;
}
static TBN_UNUSED void tbn_buf_add(TbnBuf *b, const char *s, size_t n) {
    tbn_buf_reserve(b, n);
    if (n) memcpy(b->p + b->len, s, n);
    b->len += n;
    b->p[b->len] = 0;
}
static TBN_UNUSED void tbn_buf_str(TbnBuf *b, const char *s) { tbn_buf_add(b, s, strlen(s)); }
static TBN_UNUSED void tbn_buf_free(TbnBuf *b) {
    free(b->p);
    b->p = NULL;
    b->len = 0;
    b->cap = 0;
}

/* قيمة من قاموس الرؤوس إلى نص الطلب: الأرقام غربية دائمًا، فترويسة HTTP
   ليست نصًا عربيًا ولا تُترجم أرقامها */
static TBN_UNUSED void tbn_http_value_text(TbnValue v, char *out, size_t cap) {
    switch (v.tag) {
    case 0: snprintf(out, cap, "%" PRId64, v.i); break;
    case 1: snprintf(out, cap, "%g", v.d); break;
    case 2: snprintf(out, cap, "%s", v.b ? "true" : "false"); break;
    case 3: snprintf(out, cap, "%s", v.s->data); break;
    default: out[0] = 0; break;
    }
}

/* ---------- قراءة الرابط ---------- */
typedef struct {
    char scheme[8];
    char host[256];
    char port[8];
    char path[4096];
    bool explicit_port;
} TbnUrl;

static TBN_UNUSED void tbn_url_split(const char *url, TbnUrl *u) {
    memset(u, 0, sizeof *u);
    const char *p = strstr(url, "://");
    if (!p)
        tbn_runtime_error("الرابط بلا مخطط",
                          "اكتب الرابط كاملًا: https://example.com/المسار");
    size_t sl = (size_t)(p - url);
    if (sl == 0 || sl >= sizeof u->scheme)
        tbn_runtime_error("مخطط الرابط غير صالح", "المدعوم http:// وhttps:// فقط");
    memcpy(u->scheme, url, sl);
    u->scheme[sl] = 0;
    if (strcasecmp(u->scheme, "http") != 0 && strcasecmp(u->scheme, "https") != 0) {
        char what[256];
        snprintf(what, sizeof what, "مخطط الرابط «%s» غير مدعوم", u->scheme);
        tbn_runtime_error(what, "المدعوم http:// وhttps:// فقط");
    }
    p += 3;
    const char *slash = strchr(p, '/');
    const char *hend = slash ? slash : p + strlen(p);
    /* user:pass@host — نتخطى بيانات الدخول ولا نرسلها */
    const char *at = (const char *)memchr(p, '@', (size_t)(hend - p));
    const char *hstart = at ? at + 1 : p;
    const char *colon = NULL;
    const char *host_end = hend;
    if (hstart < hend && *hstart == '[') { /* IPv6 بين قوسين: [::1]:8080 */
        const char *rb = (const char *)memchr(hstart, ']', (size_t)(hend - hstart));
        if (rb) {
            hstart++;
            host_end = rb;
            if (rb + 1 < hend && rb[1] == ':') colon = rb + 1;
        }
    } else {
        for (const char *q = hstart; q < hend; q++)
            if (*q == ':') colon = q;
        if (colon) host_end = colon;
    }
    size_t hl = (size_t)(host_end - hstart);
    if (hl == 0 || hl >= sizeof u->host)
        tbn_runtime_error("اسم المضيف في الرابط غير صالح", "اكتب اسمًا مثل example.com");
    memcpy(u->host, hstart, hl);
    u->host[hl] = 0;
    if (colon) {
        const char *pe = slash ? slash : p + strlen(p);
        size_t pl = (size_t)(pe - colon - 1);
        if (pl == 0 || pl >= sizeof u->port)
            tbn_runtime_error("رقم المنفذ في الرابط غير صالح", "اكتب منفذًا بين ١ و٦٥٥٣٥");
        memcpy(u->port, colon + 1, pl);
        u->port[pl] = 0;
        u->explicit_port = true;
    } else {
        snprintf(u->port, sizeof u->port, "%s",
                 strcasecmp(u->scheme, "https") == 0 ? "443" : "80");
    }
    if (slash) {
        size_t pl = strlen(slash);
        if (pl >= sizeof u->path)
            tbn_runtime_error("مسار الرابط طويل جدًا", "قصّر المسار إلى أقل من ٤٠٩٦ حرفًا");
        memcpy(u->path, slash, pl + 1);
    } else {
        snprintf(u->path, sizeof u->path, "%s", "/");
    }
}

/* ---------- الاتصال ---------- */
static TBN_UNUSED void tbn_http_timeout_error(void) {
    tbn_runtime_error("انتهت المهلة قبل وصول رد",
                      "زد المهلة، أو تأكد أن الخادم يعمل ويرد على هذا المنفذ");
}

#ifdef _WIN32
static TBN_UNUSED int tbn_tcp_connect(const char *host, const char *port, int64_t timeout_ms) {
    (void)timeout_ms;
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0)
        tbn_runtime_error("تعذر بدء الشبكة", "تأكد من اتصال الشبكة ثم حاول مرة أخرى");
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_family = AF_UNSPEC;
    if (getaddrinfo(host, port, &hints, &res) != 0)
        tbn_runtime_error("تعذر حل اسم المضيف", "تأكد من اسم المضيف ومن اتصال الشبكة");
    int fd = -1;
    for (struct addrinfo *ai = res; ai; ai = ai->ai_next) {
        SOCKET s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (s == INVALID_SOCKET) continue;
        if (connect(s, ai->ai_addr, (int)ai->ai_addrlen) == 0) { fd = (int)s; break; }
        closesocket(s);
    }
    freeaddrinfo(res);
    if (fd < 0)
        tbn_runtime_error("تعذر الاتصال بالخادم", "تأكد أن الخادم يعمل وأن رقم المنفذ صحيح");
    DWORD ms = (DWORD)(timeout_ms > 0 ? timeout_ms : 30000);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, (const char *)&ms, sizeof ms);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, (const char *)&ms, sizeof ms);
    return fd;
}
#else
static TBN_UNUSED int tbn_tcp_connect(const char *host, const char *port, int64_t timeout_ms) {
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_family = AF_UNSPEC;
    int gai = getaddrinfo(host, port, &hints, &res);
    if (gai != 0) {
        char what[512];
        snprintf(what, sizeof what, "تعذر حل اسم المضيف «%s»", host);
        tbn_runtime_error(what, "تأكد من اسم المضيف، ومن اتصال الشبكة، ومن إعدادات DNS");
    }
    int fd = -1, last_err = 0;
    for (struct addrinfo *ai = res; ai; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) { last_err = errno; continue; }
        /* اتصال غير حاجب بمهلة: الشبكة المقطوعة لا تجمّد البرنامج */
        int flags = fcntl(fd, F_GETFL, 0);
        if (flags < 0) flags = 0;
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
        int r = connect(fd, ai->ai_addr, ai->ai_addrlen);
        if (r == 0) { fcntl(fd, F_SETFL, flags); break; }
        if (errno == EINPROGRESS) {
            struct pollfd pf;
            pf.fd = fd;
            pf.events = POLLOUT;
            pf.revents = 0;
            int pr = poll(&pf, 1, (int)(timeout_ms > 0 ? timeout_ms : 30000));
            if (pr > 0) {
                int err = 0;
                socklen_t el = sizeof err;
                if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) == 0 && err == 0) {
                    fcntl(fd, F_SETFL, flags);
                    break;
                }
                last_err = err;
            } else if (pr == 0) {
                last_err = ETIMEDOUT;
            } else {
                last_err = errno;
            }
        } else {
            last_err = errno;
        }
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) {
        if (last_err == ETIMEDOUT) tbn_http_timeout_error();
        tbn_runtime_error("تعذر الاتصال بالخادم",
                          "تأكد أن الخادم يعمل وأن رقم المنفذ صحيح، وأن الشبكة تسمح بالخروج");
    }
    struct timeval tv;
    tv.tv_sec = (time_t)((timeout_ms > 0 ? timeout_ms : 30000) / 1000);
    tv.tv_usec = (suseconds_t)(((timeout_ms > 0 ? timeout_ms : 30000) % 1000) * 1000);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;
}
#endif

/* ---------- اتصال TLS عميل ---------- */
#ifndef TBN_TLS_OFF
/* مسار شهادات جذر إضافية يثق بها البرنامج (ثقة_جذر) */
static char tbn_tls_ca_file[1024];

static TBN_UNUSED SSL_CTX *tbn_tls_client_ctx(void) {
    SSL_CTX *ctx = SSL_CTX_new(TLS_client_method());
    if (!ctx)
        tbn_runtime_error("تعذر تهيئة TLS", "تأكد أن مكتبة OpenSSL مثبتة (حزمة libssl)");
    SSL_CTX_set_verify(ctx, TBN_SSL_VERIFY_PEER, NULL);
    if (tbn_tls_ca_file[0]) {
        if (SSL_CTX_load_verify_locations(ctx, tbn_tls_ca_file, NULL) != 1) {
            SSL_CTX_free(ctx);
            tbn_runtime_error("تعذر تحميل ملف شهادات الجذر",
                              "تأكد أن المسار ملف PEM فيه شهادة جذر صالحة");
        }
    } else if (SSL_CTX_set_default_verify_paths(ctx) != 1) {
        SSL_CTX_free(ctx);
        tbn_runtime_error("تعذر تحميل شهادات الجذر من النظام",
                          "ثبّت حزمة ca-certificates على الجهاز");
    }
    return ctx;
}
#endif

/* ---------- قراءة وكتابة على الاتصال ---------- */
static TBN_UNUSED void tbn_fd_close(int fd) {
    if (fd <= 0) return;
#ifdef _WIN32
    closesocket((SOCKET)fd);
#else
    close(fd);
#endif
}

typedef struct {
    int fd;
#ifndef TBN_TLS_OFF
    SSL *ssl;
#endif
} TbnConn;

static TBN_UNUSED void tbn_conn_close(TbnConn *c) {
#ifndef TBN_TLS_OFF
    if (c->ssl) {
        SSL_shutdown(c->ssl);
        SSL_free(c->ssl);
        c->ssl = NULL;
    }
#endif
    tbn_fd_close(c->fd);
    c->fd = -1;
}

static TBN_UNUSED int64_t tbn_conn_recv(TbnConn *c, char *buf, size_t n) {
#ifndef TBN_TLS_OFF
    if (c->ssl) {
        int r = SSL_read(c->ssl, buf, (int)n);
        if (r > 0) return r;
        int e = SSL_get_error(c->ssl, r);
        if (e == TBN_SSL_ERROR_WANT_READ || e == TBN_SSL_ERROR_WANT_WRITE)
            tbn_http_timeout_error();
        if (e == TBN_SSL_ERROR_SYSCALL && (errno == EAGAIN || errno == EWOULDBLOCK))
            tbn_http_timeout_error();
        return 0;
    }
#endif
    int64_t r = (int64_t)recv(c->fd, buf, n, 0);
#ifndef _WIN32
    if (r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) tbn_http_timeout_error();
#endif
    return r < 0 ? 0 : r;
}

static TBN_UNUSED void tbn_conn_send(TbnConn *c, const char *buf, size_t n) {
    size_t sent = 0;
    while (sent < n) {
#ifndef TBN_TLS_OFF
        if (c->ssl) {
            int w = SSL_write(c->ssl, buf + sent, (int)(n - sent));
            if (w <= 0) {
                int e = SSL_get_error(c->ssl, w);
                if (e == TBN_SSL_ERROR_WANT_WRITE || e == TBN_SSL_ERROR_WANT_READ ||
                    (e == TBN_SSL_ERROR_SYSCALL && (errno == EAGAIN || errno == EWOULDBLOCK)))
                    tbn_http_timeout_error();
                tbn_runtime_error("انقطع الاتصال قبل إرسال الطلب",
                                  "تأكد أن الخادم ما زال يعمل، ثم أعد المحاولة");
            }
            sent += (size_t)w;
            continue;
        }
#endif
        int64_t w = (int64_t)send(c->fd, buf + sent, n - sent, 0);
        if (w <= 0) {
#ifndef _WIN32
            if (errno == EAGAIN || errno == EWOULDBLOCK) tbn_http_timeout_error();
#endif
            tbn_runtime_error("انقطع الاتصال قبل إرسال الطلب",
                              "تأكد أن الخادم ما زال يعمل، ثم أعد المحاولة");
        }
        sent += (size_t)w;
    }
}

/* ---------- قارئ مُخزَّن: سطر، مقطع، أو كل ما بقي ---------- */
typedef struct {
    TbnConn *c;
    char *buf;
    size_t len, pos, cap;
    bool eof;
} TbnReader;

static TBN_UNUSED void tbn_reader_init(TbnReader *r, TbnConn *c) {
    r->c = c;
    r->buf = NULL;
    r->len = 0;
    r->pos = 0;
    r->cap = 0;
    r->eof = false;
}
static TBN_UNUSED void tbn_reader_free(TbnReader *r) {
    free(r->buf);
    r->buf = NULL;
    r->len = r->pos = r->cap = 0;
}
static TBN_UNUSED bool tbn_reader_fill(TbnReader *r) {
    if (r->eof) return false;
    if (r->pos == r->len) { r->pos = 0; r->len = 0; }
    if (r->len + 4096 > r->cap) {
        size_t cap = r->cap ? r->cap * 2 : 8192;
        while (cap < r->len + 4096) cap *= 2;
        r->buf = (char *)tbn_xrealloc(r->buf, cap);
        r->cap = cap;
    }
    int64_t got = tbn_conn_recv(r->c, r->buf + r->len, 4096);
    if (got <= 0) {
        r->eof = true;
        return false;
    }
    r->len += (size_t)got;
    return true;
}
/* سطر واحد بلا \r\n. يعيد false لو انتهى الاتصال قبل أي بايت */
static TBN_UNUSED bool tbn_reader_line(TbnReader *r, TbnBuf *out) {
    for (;;) {
        if (r->pos < r->len) {
            char *nl = (char *)memchr(r->buf + r->pos, '\n', r->len - r->pos);
            if (nl) {
                size_t n = (size_t)(nl - (r->buf + r->pos));
                size_t m = n;
                while (m > 0 && r->buf[r->pos + m - 1] == '\r') m--;
                tbn_buf_add(out, r->buf + r->pos, m);
                r->pos += n + 1;
                return true;
            }
        }
        if (!tbn_reader_fill(r)) {
            if (r->pos < r->len) {
                tbn_buf_add(out, r->buf + r->pos, r->len - r->pos);
                r->pos = r->len;
                return true;
            }
            return false;
        }
    }
}
static TBN_UNUSED void tbn_reader_exact(TbnReader *r, size_t n, TbnBuf *out) {
    while (n > 0) {
        if (r->pos == r->len && !tbn_reader_fill(r)) return;
        size_t avail = r->len - r->pos;
        size_t take = avail < n ? avail : n;
        tbn_buf_add(out, r->buf + r->pos, take);
        r->pos += take;
        n -= take;
    }
}
static TBN_UNUSED void tbn_reader_all(TbnReader *r, TbnBuf *out) {
    for (;;) {
        if (r->pos < r->len) {
            tbn_buf_add(out, r->buf + r->pos, r->len - r->pos);
            r->pos = r->len;
        }
        if (!tbn_reader_fill(r)) return;
    }
}
static TBN_UNUSED void tbn_reader_chunked(TbnReader *r, TbnBuf *out) {
    for (;;) {
        TbnBuf line;
        tbn_buf_init(&line);
        if (!tbn_reader_line(r, &line)) { tbn_buf_free(&line); return; }
        long size = strtol(line.p ? line.p : "", NULL, 16);
        tbn_buf_free(&line);
        if (size <= 0) return;
        tbn_reader_exact(r, (size_t)size, out);
        TbnBuf tail;
        tbn_buf_init(&tail);
        tbn_reader_line(r, &tail);
        tbn_buf_free(&tail);
    }
}

/* ---------- فك gzip ---------- */
static TBN_UNUSED bool tbn_gunzip(TbnBuf *b) {
#ifdef TBN_NO_ZLIB
    (void)b;
    tbn_runtime_error("فك ضغط gzip غير متاح في هذا البناء",
                      "ثبّت حزمة zlib من توزيعتك وأعد بناء البرنامج");
    return false;
#else
    if (!b->p || b->len == 0) return true;
    if (b->len > 0xFFFFFFFFu) return false;
    tbn_zstream z;
    memset(&z, 0, sizeof z);
    if (inflateInit2_(&z, 47, zlibVersion(), (int)sizeof z) != TBN_Z_OK) return false;
    TbnBuf out;
    tbn_buf_init(&out);
    z.next_in = (const tbn_zbyte *)b->p;
    z.avail_in = (tbn_zuint)b->len;
    bool ok = false;
    for (;;) {
        tbn_buf_reserve(&out, 65536);
        z.next_out = (tbn_zbyte *)(out.p + out.len);
        z.avail_out = 65536;
        int rc = inflate(&z, 0);
        size_t made = 65536 - (size_t)z.avail_out;
        out.len += made;
        out.p[out.len] = 0;
        if (rc == TBN_Z_STREAM_END) { ok = true; break; }
        if (rc != TBN_Z_OK && rc != TBN_Z_BUF_ERROR) break;
        if (rc == TBN_Z_BUF_ERROR && made == 0 && z.avail_in == 0) { ok = true; break; }
    }
    inflateEnd(&z);
    if (!ok) { tbn_buf_free(&out); return false; }
    tbn_buf_free(b);
    *b = out;
    return true;
#endif
}

/* ---------- ترويسات الرد ---------- */
static TBN_UNUSED const char *tbn_http_header(TbnMap *m, const char *name) {
    if (!m) return NULL;
    for (size_t i = 0; i < m->len; i++)
        if (strcasecmp(m->entries[i].key->data, name) == 0 &&
            m->entries[i].value.tag == 3)
            return m->entries[i].value.s->data;
    return NULL;
}

static TBN_UNUSED bool tbn_text_has(const char *hay, const char *needle) {
    if (!hay) return false;
    size_t nl = strlen(needle);
    for (const char *p = hay; *p; p++)
        if (strncasecmp(p, needle, nl) == 0) return true;
    return false;
}

static TBN_UNUSED void tbn_map_put(TbnMap *m, const char *key, TbnValue v) {
    TbnString *k = tbn_str_new(key);
    tbn_map_set(m, k, v);
    tbn_str_release(k);
}
static TBN_UNUSED void tbn_map_put_str(TbnMap *m, const char *key, const char *val) {
    TbnString *s = tbn_str_new(val ? val : "");
    tbn_map_put(m, key, tbn_val_str(s));
    tbn_str_release(s);
}

/* ---------- نتيجة الطلب ---------- */
typedef struct {
    int status;
    char reason[128];
    TbnMap *headers;
    char *body;
    size_t body_len;
    char final_url[2048];
} TbnHttp;

static TBN_UNUSED void tbn_http_free(TbnHttp *r) {
    if (r->headers) { tbn_map_release(r->headers); r->headers = NULL; }
    free(r->body);
    r->body = NULL;
    r->body_len = 0;
}

/* يحلّ Location نسبةً إلى الرابط الحالي */
static TBN_UNUSED void tbn_url_resolve(const char *base, const char *loc, char *out, size_t cap) {
    if (strncasecmp(loc, "http://", 7) == 0 || strncasecmp(loc, "https://", 8) == 0) {
        snprintf(out, cap, "%s", loc);
        return;
    }
    TbnUrl u;
    tbn_url_split(base, &u);
    char origin[400];
    if (u.explicit_port) snprintf(origin, sizeof origin, "%s://%s:%s", u.scheme, u.host, u.port);
    else snprintf(origin, sizeof origin, "%s://%s", u.scheme, u.host);
    if (loc[0] == '/') {
        snprintf(out, cap, "%s%s", origin, loc);
        return;
    }
    /* نسبي: نلصقه بمجلد المسار الحالي */
    const char *last = strrchr(u.path, '/');
    size_t dir = last ? (size_t)(last - u.path) + 1 : 1;
    snprintf(out, cap, "%s%.*s%s", origin, (int)dir, u.path, loc);
}

static TBN_UNUSED void tbn_http_do(const char *method, const char *url_in, TbnMap *hdrs,
                                   const char *body, size_t body_len,
                                   int64_t timeout_ms, bool follow, TbnHttp *out) {
    char url[2048];
    snprintf(url, sizeof url, "%s", url_in);
    char cur_method[16];
    snprintf(cur_method, sizeof cur_method, "%s", method);
    const char *cur_body = body;
    size_t cur_len = body_len;
    int redirects = 0;

    for (;;) {
        TbnUrl u;
        tbn_url_split(url, &u);
        bool tls = strcasecmp(u.scheme, "https") == 0;
        TbnConn c;
        memset(&c, 0, sizeof c);
        c.fd = -1;
        c.fd = tbn_tcp_connect(u.host, u.port, timeout_ms);
#ifndef TBN_TLS_OFF
        if (tls) {
            SSL_CTX *ctx = tbn_tls_client_ctx();
            SSL *ssl = SSL_new(ctx);
            SSL_CTX_free(ctx);
            if (!ssl) {
                tbn_fd_close(c.fd);
                tbn_runtime_error("تعذر تهيئة اتصال TLS", "تأكد أن مكتبة OpenSSL مثبتة (حزمة libssl)");
            }
            if (SSL_set_fd(ssl, c.fd) != 1) {
                SSL_free(ssl);
                tbn_fd_close(c.fd);
                tbn_runtime_error("تعذر ربط الاتصال بـTLS", "حاول مرة أخرى، أو استخدم http");
            }
            /* SNI: اسم المضيف في المصافحة، فخوادم كثيرة ترفض بلا اسم */
            SSL_ctrl(ssl, TBN_SSL_CTRL_SET_TLSEXT_HOSTNAME, 0, (void *)u.host);
            X509_VERIFY_PARAM *param = SSL_get0_param(ssl);
            char ipbuf[64];
            if (inet_pton(AF_INET, u.host, ipbuf) == 1 ||
                inet_pton(AF_INET6, u.host, ipbuf) == 1)
                X509_VERIFY_PARAM_set1_ip_asc(param, u.host);
            else
                X509_VERIFY_PARAM_set1_host(param, u.host, 0);
            if (SSL_connect(ssl) != 1) {
                /* رفض الشهادة يقع داخل المصافحة نفسها، فنفحص نتيجتها هنا
                   لنقول «شهادة غير موثوقة» لا «تعذر الاتصال» */
                long vr = SSL_get_verify_result(ssl);
                SSL_free(ssl);
                tbn_fd_close(c.fd);
                if (vr != 0) {
                    char what[512];
                    snprintf(what, sizeof what,
                             "شهادة الخادم غير موثوقة (رمز التحقق %ld)", vr);
                    tbn_runtime_error(what,
                                      "تأكد أن الرابط صحيح، أو أضف شهادة الجذر بـ«ثقة_جذر» إن كان خادمك محليًا");
                }
                tbn_runtime_error("تعذر بدء اتصال TLS",
                                  "تأكد أن الخادم يخدم https على هذا المنفذ، وأن إصدار TLS متوافق");
            }
            long verify = SSL_get_verify_result(ssl);
            if (verify != 0) {
                char what[512];
                snprintf(what, sizeof what,
                         "شهادة الخادم غير موثوقة (رمز التحقق %ld) لـ«%s»", verify, u.host);
                SSL_free(ssl);
                tbn_fd_close(c.fd);
                tbn_runtime_error(what,
                                  "تأكد أن الرابط صحيح، أو أضف شهادة الجذر بـ«ثقة_جذر» إن كان خادمك محليًا");
            }
            c.ssl = ssl;
        }
#else
        if (tls) {
            tbn_fd_close(c.fd);
            tbn_runtime_error("https غير متاح في هذا البناء",
                              "ثبّت OpenSSL (Ubuntu/Debian: sudo apt install libssl) وأعد بناء البرنامج، أو استخدم http");
        }
#endif

        /* بناء الطلب */
        TbnBuf req;
        tbn_buf_init(&req);
        tbn_buf_str(&req, cur_method);
        tbn_buf_str(&req, " ");
        tbn_buf_str(&req, u.path);
        tbn_buf_str(&req, " HTTP/1.1\r\n");
        bool has_host = false, has_ua = false, has_conn = false;
        bool has_len = false, has_enc = false;
        if (hdrs) {
            for (size_t i = 0; i < hdrs->len; i++) {
                const char *k = hdrs->entries[i].key->data;
                char v[1024];
                tbn_http_value_text(hdrs->entries[i].value, v, sizeof v);
                if (strcasecmp(k, "host") == 0) has_host = true;
                else if (strcasecmp(k, "user-agent") == 0) has_ua = true;
                else if (strcasecmp(k, "connection") == 0) has_conn = true;
                else if (strcasecmp(k, "content-length") == 0) has_len = true;
                else if (strcasecmp(k, "accept-encoding") == 0) has_enc = true;
                tbn_buf_str(&req, k);
                tbn_buf_str(&req, ": ");
                tbn_buf_str(&req, v);
                tbn_buf_str(&req, "\r\n");
            }
        }
        if (!has_host) {
            tbn_buf_str(&req, "Host: ");
            if (strchr(u.host, ':')) {
                tbn_buf_str(&req, "[");
                tbn_buf_str(&req, u.host);
                tbn_buf_str(&req, "]");
            } else {
                tbn_buf_str(&req, u.host);
            }
            if (u.explicit_port) {
                tbn_buf_str(&req, ":");
                tbn_buf_str(&req, u.port);
            }
            tbn_buf_str(&req, "\r\n");
        }
        if (!has_ua) tbn_buf_str(&req, "User-Agent: Tibyan\r\n");
        if (!has_enc) tbn_buf_str(&req, "Accept-Encoding: gzip, deflate\r\n");
        if (!has_conn) tbn_buf_str(&req, "Connection: close\r\n");
        if (!has_len && (cur_len > 0 || strcmp(cur_method, "POST") == 0 ||
                         strcmp(cur_method, "PUT") == 0 || strcmp(cur_method, "PATCH") == 0)) {
            char lenbuf[32];
            snprintf(lenbuf, sizeof lenbuf, "%zu", cur_len);
            tbn_buf_str(&req, "Content-Length: ");
            tbn_buf_str(&req, lenbuf);
            tbn_buf_str(&req, "\r\n");
        }
        tbn_buf_str(&req, "\r\n");
        if (cur_len > 0) tbn_buf_add(&req, cur_body, cur_len);
        tbn_conn_send(&c, req.p, req.len);
        tbn_buf_free(&req);

        TbnReader rd;
        tbn_reader_init(&rd, &c);

        /* سطر الحالة */
        TbnBuf line;
        tbn_buf_init(&line);
        if (!tbn_reader_line(&rd, &line))
            tbn_runtime_error("رد مشوّه",
                              "الخادم أغلق الاتصال قبل أن يرسل سطر الحالة؛ تأكد أنه خادم HTTP");
        if (strncmp(line.p, "HTTP/", 5) != 0)
            tbn_runtime_error("رد مشوّه", "سطر الحالة لا يبدأ بـHTTP/؛ هذا ليس رد HTTP");
        const char *sp = strchr(line.p + 5, ' ');
        if (!sp || !isdigit((unsigned char)sp[1]))
            tbn_runtime_error("رد مشوّه", "سطر الحالة لا يحمل رمز حالة صحيحًا");
        int status = (int)strtol(sp + 1, NULL, 10);
        if (status < 100 || status > 599)
            tbn_runtime_error("رد مشوّه", "رمز الحالة خارج المدى ١٠٠..٥٩٩");
        char reason[128];
        snprintf(reason, sizeof reason, "%s", sp + 1);
        {
            char *rp = reason;
            while (*rp && *rp != ' ') rp++;
            while (*rp == ' ') rp++;
            char clean[128];
            snprintf(clean, sizeof clean, "%s", rp);
            snprintf(reason, sizeof reason, "%s", clean);
        }
        tbn_buf_free(&line);

        /* الرؤوس */
        TbnMap *hmap = tbn_map_new();
        for (;;) {
            TbnBuf h;
            tbn_buf_init(&h);
            if (!tbn_reader_line(&rd, &h)) { tbn_buf_free(&h); break; }
            if (h.len == 0) { tbn_buf_free(&h); break; }
            char *colon = strchr(h.p, ':');
            if (!colon) { tbn_buf_free(&h); continue; }
            *colon = 0;
            char name[256];
            size_t k = 0;
            for (const char *q = h.p; *q && k + 1 < sizeof name; q++)
                name[k++] = (char)tolower((unsigned char)*q);
            name[k] = 0;
            char *val = colon + 1;
            while (*val == ' ' || *val == '\t') val++;
            char *ve = val + strlen(val);
            while (ve > val && (ve[-1] == ' ' || ve[-1] == '\t')) *--ve = 0;
            TbnString *key = tbn_str_new(name);
            if (tbn_map_contains(hmap, key)) {
                TbnValue old = tbn_map_get(hmap, key);
                TbnBuf joined;
                tbn_buf_init(&joined);
                if (old.tag == 3) tbn_buf_str(&joined, old.s->data);
                tbn_buf_str(&joined, ", ");
                tbn_buf_str(&joined, val);
                TbnString *js = tbn_str_new(joined.p ? joined.p : "");
                tbn_map_set(hmap, key, tbn_val_str(js));
                tbn_str_release(js);
                tbn_buf_free(&joined);
                tbn_value_release(old);
            } else {
                TbnString *vs = tbn_str_new(val);
                tbn_map_set(hmap, key, tbn_val_str(vs));
                tbn_str_release(vs);
            }
            tbn_str_release(key);
            tbn_buf_free(&h);
        }

        /* الجسم */
        TbnBuf b;
        tbn_buf_init(&b);
        if (strcmp(cur_method, "HEAD") != 0) {
            const char *te = tbn_http_header(hmap, "transfer-encoding");
            const char *cl = tbn_http_header(hmap, "content-length");
            if (te && tbn_text_has(te, "chunked")) {
                tbn_reader_chunked(&rd, &b);
            } else if (cl) {
                long long n = strtoll(cl, NULL, 10);
                if (n < 0) n = 0;
                if (n > 0) tbn_reader_exact(&rd, (size_t)n, &b);
            } else {
                tbn_reader_all(&rd, &b);
            }
            const char *ce = tbn_http_header(hmap, "content-encoding");
            if (ce && (tbn_text_has(ce, "gzip") || tbn_text_has(ce, "deflate"))) {
                if (!tbn_gunzip(&b))
                    tbn_runtime_error("تعذر فك ضغط الرد",
                                      "الرد مضغوط بصيغة غير صالحة؛ جرّب طلبه بلا ضغط");
            } else if (ce && ce[0] && !tbn_text_has(ce, "identity")) {
                char what[256];
                snprintf(what, sizeof what, "ترميز ضغط غير مدعوم في الرد: «%s»", ce);
                tbn_runtime_error(what, "المدعوم gzip وdeflate؛ اطلب gzip في ترويسة Accept-Encoding");
            }
        }
        tbn_reader_free(&rd);
        tbn_conn_close(&c);

        /* التحويلات */
        if (follow && (status == 301 || status == 302 || status == 303 ||
                       status == 307 || status == 308)) {
            const char *loc = tbn_http_header(hmap, "location");
            if (loc && *loc) {
                if (++redirects > 10) {
                    tbn_map_release(hmap);
                    tbn_buf_free(&b);
                    tbn_runtime_error("تحويلات كثيرة متتابعة",
                                      "تأكد أن الرابط النهائي صحيح، أو أوقف المتابعة");
                }
                char next[2048];
                tbn_url_resolve(url, loc, next, sizeof next);
                snprintf(url, sizeof url, "%s", next);
                if (status == 303 ||
                    ((status == 301 || status == 302) && strcmp(cur_method, "POST") == 0)) {
                    snprintf(cur_method, sizeof cur_method, "%s", "GET");
                    cur_body = NULL;
                    cur_len = 0;
                }
                tbn_map_release(hmap);
                tbn_buf_free(&b);
                continue;
            }
        }

        out->status = status;
        snprintf(out->reason, sizeof out->reason, "%s", reason);
        out->headers = hmap;
        out->body = b.p;
        out->body_len = b.len;
        snprintf(out->final_url, sizeof out->final_url, "%s", url);
        return;
    }
}

/* ---------- بدائيات اللغة ---------- */

/* جلب_رابط: النص وحده، للتوافق مع ما كان قبل https */
static TBN_UNUSED TbnString *tbn_net_get(TbnString *url) {
    if (!url) tbn_null_error();
    TbnHttp res;
    memset(&res, 0, sizeof res);
    tbn_http_do("GET", url->data, NULL, NULL, 0, 30000, true, &res);
    TbnString *out = tbn_str_new_len(res.body ? res.body : "", res.body_len);
    tbn_http_free(&res);
    return out;
}

/* شبكة_طلب: الطريقة والرؤوس والجسم والمهلة (بالمللي ثانية) والمتابعة، ورد كامل */
static TBN_UNUSED TbnMap *tbn_net_fetch(TbnString *url, TbnString *method, TbnMap *headers,
                                        TbnString *body, int64_t timeout_ms, bool follow) {
    if (!url) tbn_null_error();
    char m[16];
    snprintf(m, sizeof m, "%s", (method && method->len) ? method->data : "GET");
    for (char *q = m; *q; q++) *q = (char)toupper((unsigned char)*q);
    static const char *allowed[] = { "GET", "POST", "PUT", "PATCH", "DELETE", "HEAD", "OPTIONS", NULL };
    bool ok = false;
    for (int i = 0; allowed[i]; i++)
        if (strcmp(m, allowed[i]) == 0) ok = true;
    if (!ok)
        tbn_runtime_error("طريقة HTTP غير مدعومة",
                          "المدعوم: GET وPOST وPUT وPATCH وDELETE وHEAD وOPTIONS");
    if (timeout_ms <= 0) timeout_ms = 30000;
    TbnHttp res;
    memset(&res, 0, sizeof res);
    tbn_http_do(m, url->data, headers, body ? body->data : NULL,
                body ? body->len : 0, timeout_ms, follow, &res);
    TbnMap *out = tbn_map_new();
    tbn_map_put(out, "الحالة", tbn_val_int(res.status));
    tbn_map_put_str(out, "السبب", res.reason);
    if (res.headers) {
        tbn_map_put(out, "الرؤوس", tbn_val_map(res.headers));
        tbn_map_release(res.headers);
        res.headers = NULL;
    } else {
        TbnMap *empty = tbn_map_new();
        tbn_map_put(out, "الرؤوس", tbn_val_map(empty));
        tbn_map_release(empty);
    }
    {
        TbnString *b = tbn_str_new_len(res.body ? res.body : "", res.body_len);
        tbn_map_put(out, "الجسم", tbn_val_str(b));
        tbn_str_release(b);
    }
    tbn_map_put_str(out, "الرابط", res.final_url);
    tbn_http_free(&res);
    return out;
}

/* ثقة_جذر: ملف شهادات جذر إضافية يُستخدم في كل اتصال TLS بعده */
static TBN_UNUSED void tbn_net_trust(TbnString *path) {
    if (!path) tbn_null_error();
#ifdef TBN_TLS_OFF
    tbn_runtime_error("https غير متاح في هذا البناء",
                      "ثبّت OpenSSL (Ubuntu/Debian: sudo apt install libssl) وأعد بناء البرنامج، أو استخدم http");
#else
    if (path->len == 0 || path->len >= sizeof tbn_tls_ca_file)
        tbn_runtime_error("مسار شهادات الجذر غير صالح", "مرّر مسار ملف PEM قصيرًا وصالحًا");
    snprintf(tbn_tls_ca_file, sizeof tbn_tls_ca_file, "%s", path->data);
#endif
}

#ifndef TBN_TLS_OFF
/* سجلّ اتصالات TLS وخوادمها: مقابض صحيحة كما في المقابس، فتمرّ قراءتها
   وكتابتها من نفس دوال الشبكة بلا دوال موازية */
#define TBN_TLS_CONNS 32
#define TBN_TLS_SERVERS 8
static struct { int fd; SSL *ssl; } tbn_tls_conns[TBN_TLS_CONNS];
static struct { int fd; SSL_CTX *ctx; } tbn_tls_servers[TBN_TLS_SERVERS];

static TBN_UNUSED SSL *tbn_tls_conn_at(int64_t fd) {
    for (int i = 0; i < TBN_TLS_CONNS; i++)
        if (tbn_tls_conns[i].fd == (int)fd && tbn_tls_conns[i].ssl) return tbn_tls_conns[i].ssl;
    return NULL;
}
static TBN_UNUSED void tbn_tls_conn_add(int fd, SSL *ssl) {
    for (int i = 0; i < TBN_TLS_CONNS; i++)
        if (!tbn_tls_conns[i].ssl) {
            tbn_tls_conns[i].fd = fd;
            tbn_tls_conns[i].ssl = ssl;
            return;
        }
    tbn_runtime_error("بلغت حد اتصالات TLS في وقت واحد",
                      "أغلق اتصالات انتهيت منها بـأغلق_مقبس قبل فتح غيرها");
}
static TBN_UNUSED void tbn_tls_conn_remove(int fd) {
    for (int i = 0; i < TBN_TLS_CONNS; i++)
        if (tbn_tls_conns[i].fd == fd && tbn_tls_conns[i].ssl) {
            tbn_tls_conns[i].fd = 0;
            tbn_tls_conns[i].ssl = NULL;
        }
}
static TBN_UNUSED SSL_CTX *tbn_tls_server_at(int64_t fd) {
    for (int i = 0; i < TBN_TLS_SERVERS; i++)
        if (tbn_tls_servers[i].fd == (int)fd && tbn_tls_servers[i].ctx)
            return tbn_tls_servers[i].ctx;
    return NULL;
}

/* نقل TLS: يُسجَّل في قلب المقابس، فتصير استقبل_نص/أرسل_بايتات شفافة */
static TBN_UNUSED bool tbn_tls_owns(int64_t h) { return tbn_tls_conn_at(h) != NULL; }
static TBN_UNUSED int64_t tbn_tls_read(int64_t h, char *buf, size_t n) {
    SSL *ssl = tbn_tls_conn_at(h);
    if (!ssl) return 0;
    int r = SSL_read(ssl, buf, (int)n);
    if (r > 0) return r;
    int e = SSL_get_error(ssl, r);
    if (e == TBN_SSL_ERROR_WANT_READ || e == TBN_SSL_ERROR_WANT_WRITE) return -1;
    if (e == TBN_SSL_ERROR_SYSCALL && (errno == EAGAIN || errno == EWOULDBLOCK)) return -1;
    return 0;
}
static TBN_UNUSED int64_t tbn_tls_write(int64_t h, const char *buf, size_t n) {
    SSL *ssl = tbn_tls_conn_at(h);
    if (!ssl) return -1;
    size_t sent = 0;
    while (sent < n) {
        int w = SSL_write(ssl, buf + sent, (int)(n - sent));
        if (w <= 0) {
            int e = SSL_get_error(ssl, w);
            if (e == TBN_SSL_ERROR_WANT_READ || e == TBN_SSL_ERROR_WANT_WRITE) return -1;
            return sent > 0 ? (int64_t)sent : -1;
        }
        sent += (size_t)w;
    }
    return (int64_t)sent;
}
static TBN_UNUSED void tbn_tls_finish(int64_t h) {
    SSL *ssl = tbn_tls_conn_at(h);
    if (!ssl) return;
    SSL_shutdown(ssl);
    SSL_free(ssl);
    tbn_tls_conn_remove((int)h);
}

static TBN_UNUSED TbnTransport tbn_tls_transport = {
    tbn_tls_owns, tbn_tls_read, tbn_tls_write, tbn_tls_finish
};
static TBN_UNUSED void tbn_tls_register(void) { tbn_transport = &tbn_tls_transport; }

static TBN_UNUSED int64_t tbn_tls_server_begin(int64_t port, TbnString *cert, TbnString *key) {
    if (!cert || !key) tbn_null_error();
    if (access(cert->data, R_OK) != 0) {
        char what[512];
        snprintf(what, sizeof what, "ملف الشهادة غير موجود: «%s»", cert->data);
        tbn_runtime_error(what, "مرّر مسار ملف شهادة PEM صالحًا");
    }
    if (access(key->data, R_OK) != 0) {
        char what[512];
        snprintf(what, sizeof what, "ملف المفتاح غير موجود: «%s»", key->data);
        tbn_runtime_error(what, "مرّر مسار ملف مفتاح PEM صالحًا");
    }
    SSL_CTX *ctx = SSL_CTX_new(TLS_server_method());
    if (!ctx)
        tbn_runtime_error("تعذر تهيئة TLS للخادم", "تأكد أن مكتبة OpenSSL مثبتة (حزمة libssl)");
    if (SSL_CTX_use_certificate_file(ctx, cert->data, TBN_SSL_FILETYPE_PEM) != 1) {
        SSL_CTX_free(ctx);
        tbn_runtime_error("تعذر قراءة الشهادة",
                          "تأكد أن الملف شهادة PEM، وأنها تبدأ بـBEGIN CERTIFICATE");
    }
    if (SSL_CTX_use_PrivateKey_file(ctx, key->data, TBN_SSL_FILETYPE_PEM) != 1) {
        SSL_CTX_free(ctx);
        tbn_runtime_error("تعذر قراءة المفتاح",
                          "تأكد أن الملف مفتاح PEM غير محمي بكلمة سر، ويبدأ بـBEGIN PRIVATE KEY");
    }
    if (SSL_CTX_check_private_key(ctx) != 1) {
        SSL_CTX_free(ctx);
        tbn_runtime_error("المفتاح لا يطابق الشهادة",
                          "ولّد الشهادة والمفتاح معًا، أو استخدم المفتاح الذي وُلّدت به الشهادة");
    }
    int64_t fd = tbn_sock_listen(port);
    int slot = -1;
    for (int i = 0; i < TBN_TLS_SERVERS; i++)
        if (!tbn_tls_servers[i].ctx) { slot = i; break; }
    if (slot < 0) {
        SSL_CTX_free(ctx);
        tbn_sock_close(fd);
        tbn_runtime_error("بلغت حد خوادم TLS في وقت واحد",
                          "أغلق خادمًا انتهيت منه قبل فتح غيره");
    }
    tbn_tls_servers[slot].fd = (int)fd;
    tbn_tls_servers[slot].ctx = ctx;
    tbn_tls_register();
    return fd;
}

static TBN_UNUSED int64_t tbn_tls_server_accept(int64_t server) {
    SSL_CTX *ctx = tbn_tls_server_at(server);
    if (!ctx)
        tbn_runtime_error("هذا المقبس ليس خادمًا مؤمّنًا",
                          "افتح الخادم بـابدأ_مؤمّن قبل اقبل_مؤمّن");
    int64_t fd = tbn_sock_accept(server);
    SSL *ssl = SSL_new(ctx);
    if (!ssl) {
        tbn_sock_close(fd);
        tbn_runtime_error("تعذر تهيئة اتصال TLS", "تأكد أن مكتبة OpenSSL مثبتة (حزمة libssl)");
    }
    if (SSL_set_fd(ssl, (int)fd) != 1 || SSL_accept(ssl) != 1) {
        /* عميل رفض الشهادة أو ليس TLS أصلًا: حدث متوقع في خادم مفتوح،
           فلا نسقط الخادم كلَّه. نغلق هذا الاتصال ونعيد صفرًا. */
        SSL_free(ssl);
        tbn_sock_close(fd);
        return 0;
    }
    tbn_tls_conn_add((int)fd, ssl);
    tbn_tls_register();
    return fd;
}

static TBN_UNUSED int64_t tbn_tls_connect(TbnString *host, int64_t port) {
    if (!host) tbn_null_error();
    char pbuf[16];
    snprintf(pbuf, sizeof pbuf, "%d", (int)port);
    int fd = tbn_tcp_connect(host->data, pbuf, 30000);
    SSL_CTX *ctx = tbn_tls_client_ctx();
    SSL *ssl = SSL_new(ctx);
    SSL_CTX_free(ctx);
    if (!ssl) {
        tbn_fd_close(fd);
        tbn_runtime_error("تعذر تهيئة اتصال TLS", "تأكد أن مكتبة OpenSSL مثبتة (حزمة libssl)");
    }
    if (SSL_set_fd(ssl, fd) != 1) {
        SSL_free(ssl);
        tbn_fd_close(fd);
        tbn_runtime_error("تعذر ربط الاتصال بـTLS", "حاول مرة أخرى");
    }
    SSL_ctrl(ssl, TBN_SSL_CTRL_SET_TLSEXT_HOSTNAME, 0, (void *)host->data);
    X509_VERIFY_PARAM *param = SSL_get0_param(ssl);
    char ipbuf[64];
    if (inet_pton(AF_INET, host->data, ipbuf) == 1 ||
        inet_pton(AF_INET6, host->data, ipbuf) == 1)
        X509_VERIFY_PARAM_set1_ip_asc(param, host->data);
    else
        X509_VERIFY_PARAM_set1_host(param, host->data, 0);
    if (SSL_connect(ssl) != 1) {
        long vr = SSL_get_verify_result(ssl);
        SSL_free(ssl);
        tbn_fd_close(fd);
        if (vr != 0) {
            char what[512];
            snprintf(what, sizeof what, "شهادة الخادم غير موثوقة (رمز التحقق %ld)", vr);
            tbn_runtime_error(what,
                              "تأكد أن الرابط صحيح، أو أضف شهادة الجذر بـ«ثقة_جذر» إن كان خادمك محليًا");
        }
        tbn_runtime_error("تعذر بدء اتصال TLS",
                          "تأكد أن الخادم يخدم https على هذا المنفذ، وأن إصدار TLS متوافق");
    }
    long verify = SSL_get_verify_result(ssl);
    if (verify != 0) {
        char what[512];
        snprintf(what, sizeof what, "شهادة الخادم غير موثوقة (رمز التحقق %ld) لـ«%s»",
                 verify, host->data);
        SSL_free(ssl);
        tbn_fd_close(fd);
        tbn_runtime_error(what,
                          "تأكد أن الرابط صحيح، أو أضف شهادة الجذر بـ«ثقة_جذر» إن كان خادمك محليًا");
    }
    tbn_tls_conn_add(fd, ssl);
    tbn_tls_register();
    return fd;
}
#else
/* بلا OpenSSL: لا TLS في هذا البناء، والأخطاء تشرح البديل */
static TBN_UNUSED int64_t tbn_tls_server_begin(int64_t port, TbnString *cert, TbnString *key) {
    (void)port; (void)cert; (void)key;
    tbn_runtime_error("خادم https غير متاح في هذا البناء",
                      "ثبّت OpenSSL (Ubuntu/Debian: sudo apt install libssl) وأعد بناء البرنامج، أو استخدم http");
    return 0;
}
static TBN_UNUSED int64_t tbn_tls_server_accept(int64_t server) {
    (void)server;
    tbn_runtime_error("خادم https غير متاح في هذا البناء",
                      "ثبّت OpenSSL (Ubuntu/Debian: sudo apt install libssl) وأعد بناء البرنامج، أو استخدم http");
    return 0;
}
static TBN_UNUSED int64_t tbn_tls_connect(TbnString *host, int64_t port) {
    (void)host; (void)port;
    tbn_runtime_error("https غير متاح في هذا البناء",
                      "ثبّت OpenSSL (Ubuntu/Debian: sudo apt install libssl) وأعد بناء البرنامج، أو استخدم http");
    return 0;
}
#endif
