/* ---- بي_دي_إف: بايتات الملف وفكّ ضغط Flate تحت السطح ----
   القاعدة: التحليل كله بتبيان. النص في تبيان سلسلة بايتات بطول معلوم، لكن
   اللغة لا تعطي بايتًا واحدًا من نص، ولا تفكّ ضغط zlib. فهذان هما
   البدائيان الوحيدان هنا: الوصول إلى بايتات الملف، وفكّ الضغط بمكتبة zlib
   المثبّتة في النظام. لا محرك PDF في C، ولا مكتبة PDF خارجية. */
/* zlib بلا هيدرات: نفس التصريحات التي في runtime_tls.c، بحرس مشترك حتى
   يستورد برنامج واحد «شبكة» و«بي_دي_إف» معًا فيُبنى بلا تعارض. */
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
#define tbn_inflate_init2(strm, bits) inflateInit2_((strm), (bits), zlibVersion(), (int)sizeof(tbn_zstream))

/* يقرأ الملف كله بايتًا كما هو، بلا تفسير ولا ترميز. فشل القراءة يعطي نصًا فارغًا. */
static TBN_UNUSED TbnString *tbn_pdf_read_bytes(TbnString *path) {
    if (!path) tbn_null_error();
    FILE *f = fopen(path->data, "rb");
    if (!f) return tbn_str_new_len("", 0);
    size_t cap = 65536, n = 0;
    char *buf = (char *)malloc(cap);
    if (!buf) { fclose(f); return tbn_str_new_len("", 0); }
    for (;;) {
        if (n + 8192 > cap) {
            size_t ncap = cap * 2;
            char *nb = (char *)realloc(buf, ncap);
            if (!nb) { free(buf); fclose(f); return tbn_str_new_len("", 0); }
            buf = nb; cap = ncap;
        }
        size_t r = fread(buf + n, 1, 8192, f);
        n += r;
        if (r < 8192) break;
    }
    fclose(f);
    TbnString *out = tbn_str_new_len(buf, n);
    free(buf);
    return out;
}

/* بايت واحد: ٠..٢٥٥، أو -١ إن كان الفهرس خارج النص. */
static TBN_UNUSED int64_t tbn_pdf_byte_at(TbnString *s, int64_t idx) {
    if (!s) tbn_null_error();
    if (idx < 0 || (uint64_t)idx >= (uint64_t)s->len) return -1;
    return (int64_t)(unsigned char)s->data[idx];
}

/* مقطع بايتات: بداية وطول بالبايتات لا بالحروف. الحدود تُقصّ بلا خطأ،
   فالمحلّل يطلب مقاطع عند حدود الملف بلا فحص مسبق. */
static TBN_UNUSED TbnString *tbn_pdf_slice(TbnString *s, int64_t start, int64_t len) {
    if (!s) tbn_null_error();
    if (start < 0) start = 0;
    if (len < 0) len = 0;
    if ((uint64_t)start > (uint64_t)s->len) start = (int64_t)s->len;
    if ((uint64_t)len > (uint64_t)s->len - (uint64_t)start) len = (int64_t)s->len - start;
    return tbn_str_new_len(s->data + start, (size_t)len);
}

/* أول موضع للإبرة عند أو بعد «من»، أو -١. */
static TBN_UNUSED int64_t tbn_pdf_find(TbnString *s, TbnString *needle, int64_t from) {
    if (!s || !needle) tbn_null_error();
    if (from < 0) from = 0;
    if ((uint64_t)from > (uint64_t)s->len) return -1;
    if (needle->len == 0) return from;
    if ((uint64_t)needle->len > (uint64_t)s->len - (uint64_t)from) return -1;
    /* بحث بايتات مباشر: memmem ليست في C11، فنكتبها بلا اعتماد على المنصة */
    size_t limit = s->len - needle->len;
    for (size_t i = (size_t)from; i <= limit; i++)
        if (s->data[i] == needle->data[0] &&
            memcmp(s->data + i, needle->data, needle->len) == 0)
            return (int64_t)i;
    return -1;
}

/* آخر موضع للإبرة عند أو قبل «من» (بحث عكسي)، أو -١. من < ٠ يعني من آخر النص. */
static TBN_UNUSED int64_t tbn_pdf_rfind(TbnString *s, TbnString *needle, int64_t from) {
    if (!s || !needle) tbn_null_error();
    if (needle->len == 0) return from < 0 ? (int64_t)s->len : from;
    if ((uint64_t)needle->len > (uint64_t)s->len) return -1;
    int64_t last = (int64_t)s->len - (int64_t)needle->len;
    if (from < 0 || from > last) from = last;
    for (int64_t i = from; i >= 0; i--)
        if (memcmp(s->data + i, needle->data, needle->len) == 0) return i;
    return -1;
}

/* أول موضع عند أو بعد «من» فيه بايت من «مجموعة»، أو -١.
   هذا هو الفاصل الذي يخلي تقسيم المحتوى إلى رموز بنداء واحد لكل رمز. */
static TBN_UNUSED int64_t tbn_pdf_span(TbnString *s, int64_t from, TbnString *set) {
    if (!s || !set) tbn_null_error();
    if (from < 0) from = 0;
    if ((uint64_t)from > (uint64_t)s->len) return -1;
    unsigned char in_set[256];
    memset(in_set, 0, sizeof in_set);
    for (size_t i = 0; i < set->len; i++) in_set[(unsigned char)set->data[i]] = 1;
    for (size_t i = (size_t)from; i < s->len; i++)
        if (in_set[(unsigned char)s->data[i]]) return (int64_t)i;
    return -1;
}

/* فكّ ضغط Flate: zlib أو deflate خام، أيهما نُجح. الفشل يعطي نصًا فارغًا. */
static TBN_UNUSED TbnString *tbn_pdf_inflate(TbnString *in) {
    if (!in) tbn_null_error();
    if (in->len == 0) return tbn_str_new_len("", 0);
    size_t cap = in->len * 4 + 4096, n = 0;
    if (cap < 65536) cap = 65536;
    char *buf = (char *)malloc(cap);
    if (!buf) return tbn_str_new_len("", 0);
    bool ok = false;
    for (int attempt = 0; attempt < 2 && !ok; attempt++) {
        tbn_zstream zs;
        memset(&zs, 0, sizeof zs);
        /* المحاولة الأولى: ترويسة zlib، والثانية: deflate خام */
        if (tbn_inflate_init2(&zs, attempt == 0 ? 15 : -15) != TBN_Z_OK) continue;
        zs.next_in = (const tbn_zbyte *)in->data;
        zs.avail_in = (tbn_zuint)in->len;
        n = 0;
        int rc = TBN_Z_OK;
        for (;;) {
            if (n + 32768 > cap) {
                size_t ncap = cap * 2;
                char *nb = (char *)realloc(buf, ncap);
                if (!nb) { rc = TBN_Z_BUF_ERROR; break; }
                buf = nb; cap = ncap;
            }
            zs.next_out = (tbn_zbyte *)(buf + n);
            zs.avail_out = (tbn_zuint)(cap - n);
            rc = inflate(&zs, 0);
            n = cap - zs.avail_out;
            if (rc == TBN_Z_STREAM_END) { ok = true; break; }
            if (rc != TBN_Z_OK) break;
            if (zs.avail_in == 0 && zs.avail_out != 0) break;
        }
        inflateEnd(&zs);
        if (ok) break;
    }
    TbnString *out = ok ? tbn_str_new_len(buf, n) : tbn_str_new_len("", 0);
    free(buf);
    return out;
}

/* بايت واحد كنص من بايت واحد: بناء سلاسل PDF الخام بلا ترميز UTF-8 */
static TBN_UNUSED TbnString *tbn_pdf_byte_string(int64_t b) {
    char c = (char)(b & 0xFF);
    return tbn_str_new_len(&c, 1);
}

/* نقطة يونيكود إلى UTF-8: مخرج النص كله يُبنى بهذه، فيبقى الملف نصًا صحيحًا. */
static TBN_UNUSED TbnString *tbn_pdf_codepoint(int64_t cp) {
    char b[4];
    size_t n;
    if (cp < 0 || cp > 0x10FFFF) return tbn_str_new_len("", 0);
    if (cp < 0x80) { b[0] = (char)cp; n = 1; }
    else if (cp < 0x800) {
        b[0] = (char)(0xC0 | (cp >> 6));
        b[1] = (char)(0x80 | (cp & 0x3F));
        n = 2;
    } else if (cp < 0x10000) {
        b[0] = (char)(0xE0 | (cp >> 12));
        b[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        b[2] = (char)(0x80 | (cp & 0x3F));
        n = 3;
    } else {
        b[0] = (char)(0xF0 | (cp >> 18));
        b[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        b[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        b[3] = (char)(0x80 | (cp & 0x3F));
        n = 4;
    }
    return tbn_str_new_len(b, n);
}

/* مقارنة بايتات: ٠ إن تساوت، وإلا فرق أول بايت مختلف. لا تستخدم == على
   نص فيه صفر، لأن مقارنة النصوص في اللغة تتوقف عند الصفر. */
static TBN_UNUSED int64_t tbn_pdf_compare(TbnString *a, TbnString *b) {
    if (!a || !b) tbn_null_error();
    size_t n = a->len < b->len ? a->len : b->len;
    int c = memcmp(a->data, b->data, n);
    if (c != 0) return (int64_t)c;
    if (a->len == b->len) return 0;
    return a->len < b->len ? -1 : 1;
}

/* هل يبدأ النص بالإبرة؟ (بايتات لا حروف) */
static TBN_UNUSED bool tbn_pdf_starts(TbnString *s, TbnString *prefix) {
    if (!s || !prefix) tbn_null_error();
    if (prefix->len > s->len) return false;
    return memcmp(s->data, prefix->data, prefix->len) == 0;
}
