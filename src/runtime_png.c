/* ---- صور: فكّ PNG إلى بكسلات تحت السطح ----
   القاعدة نفسها التي في بي_دي_إف: اللغة لا تفكّ ضغط zlib، ولا تعطي بايتًا
   من نص بسرعة كافية لملايين البكسلات. فهذا هو البدائي الوحيد هنا: قراءة
   ملف PNG كاملًا وإرجاع عرضه وارتفاعه وبكسلاته في نص بايتات بطول معلوم.
   كل ما فوق ذلك (رسم، تحليل، قص) يُكتب بتبيان. */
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
#define tbn_png_inflate_init(strm, bits) inflateInit2_((strm), (bits), zlibVersion(), (int)sizeof(tbn_zstream))

/* PNG: توقيع ثمانية بايتات، ثم مقاطع، كل مقطع طوله أربعة بايتات كبيرة
   الترتيب ونوعه أربعة حروف وبياناته ثم CRC. */
static const unsigned char tbn_png_sig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };

static TBN_UNUSED uint32_t tbn_png_u32(const unsigned char *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

/* يفكّ ضغط مجرى Flate إلى مخزن ينمو، ويُرجع صح عند النجاح. */
static TBN_UNUSED bool tbn_png_inflate(const unsigned char *in, size_t inlen,
                                       unsigned char **out, size_t *outlen) {
    size_t cap = inlen * 4 + 65536, n = 0;
    unsigned char *buf = (unsigned char *)malloc(cap);
    if (!buf) return false;
    tbn_zstream zs;
    memset(&zs, 0, sizeof zs);
    if (tbn_png_inflate_init(&zs, 15) != TBN_Z_OK) { free(buf); return false; }
    zs.next_in = (const tbn_zbyte *)in;
    zs.avail_in = (tbn_zuint)inlen;
    bool ok = false;
    for (;;) {
        if (n + 65536 > cap) {
            size_t ncap = cap * 2;
            unsigned char *nb = (unsigned char *)realloc(buf, ncap);
            if (!nb) break;
            buf = nb; cap = ncap;
        }
        zs.next_out = (tbn_zbyte *)(buf + n);
        zs.avail_out = (tbn_zuint)(cap - n);
        int rc = inflate(&zs, 0);
        n = cap - zs.avail_out;
        if (rc == TBN_Z_STREAM_END) { ok = true; break; }
        if (rc != TBN_Z_OK) break;
        if (zs.avail_in == 0 && zs.avail_out != 0) break;
    }
    inflateEnd(&zs);
    if (!ok) { free(buf); return false; }
    *out = buf;
    *outlen = n;
    return true;
}

/* مرشح السطر في PNG: ٠ بلا، ١ الفرق عن اليسار، ٢ الفرق عن السطر السابق،
   ٣ الفرق عن متوسط اليسار وأعلى، ٤ Paeth. كلها على بايتات السطر نفسه
   بلا تجميع، فالاستعادة بايتًا بايتًا بالترتيب. */
static TBN_UNUSED unsigned char tbn_png_paeth(int a, int b, int c) {
    int p = a + b - c;
    int pa = p > a ? p - a : a - p;
    int pb = p > b ? p - b : b - p;
    int pc = p > c ? p - c : c - p;
    if (pa <= pb && pa <= pc) return (unsigned char)a;
    if (pb <= pc) return (unsigned char)b;
    return (unsigned char)c;
}

/* يقرأ ملف PNG ويُرجع قاموسًا: العرض، الارتفاع، القنوات، والبكسلات نصًا
   بايتيًّا صفًا بعد صف، من أعلى إلى أسفل، بلا حشو بين الصفوف. */
static TBN_UNUSED TbnMap *tbn_png_decode(TbnString *path) {
    if (!path) tbn_null_error();
    FILE *f = fopen(path->data, "rb");
    if (!f) {
        char msg[512];
        snprintf(msg, sizeof msg, "لا يمكن فتح ملف الصورة: %s", path->data);
        tbn_runtime_error(msg, "تأكد من وجود الملف ومن صحة مساره");
    }
    size_t cap = 65536, len = 0;
    unsigned char *raw = (unsigned char *)malloc(cap);
    if (!raw) { fclose(f); tbn_runtime_error("نفدت الذاكرة", "قلّل حجم الصورة أو حرّر ذاكرة"); }
    for (;;) {
        if (len + 65536 > cap) {
            size_t ncap = cap * 2;
            unsigned char *nb = (unsigned char *)realloc(raw, ncap);
            if (!nb) { free(raw); fclose(f); tbn_runtime_error("نفدت الذاكرة", "قلّل حجم الصورة"); }
            raw = nb; cap = ncap;
        }
        size_t r = fread(raw + len, 1, 65536, f);
        len += r;
        if (r < 65536) break;
    }
    fclose(f);
    if (len < 8 || memcmp(raw, tbn_png_sig, 8) != 0) {
        free(raw);
        tbn_runtime_error("الملف ليس PNG",
                          "تأكد أن الملف صورة PNG تبدأ بتوقيعها، لا JPEG ولا GIF ولا صورة أخرى");
    }
    uint32_t width = 0, height = 0;
    int depth = 0, ctype = 0, interlace = 0;
    bool have_ihdr = false, have_iend = false;
    unsigned char *idat = NULL;
    size_t idat_len = 0, idat_cap = 0;
    size_t pos = 8;
    while (pos + 8 <= len) {
        uint32_t clen = tbn_png_u32(raw + pos);
        const unsigned char *type = raw + pos + 4;
        if (pos + 12 + (size_t)clen > len) {
            free(raw); free(idat);
            tbn_runtime_error("ملف PNG مقطوع", "أعد تنزيل الصورة أو أعد حفظها، فمقطعها الأخير ناقص");
        }
        const unsigned char *data = raw + pos + 8;
        if (memcmp(type, "IHDR", 4) == 0) {
            if (clen < 13) {
                free(raw); free(idat);
                tbn_runtime_error("ترويسة PNG تالفة", "أعد حفظ الصورة ببرنامج صور سليم");
            }
            width = tbn_png_u32(data);
            height = tbn_png_u32(data + 4);
            depth = data[8];
            ctype = data[9];
            int comp = data[10], filt = data[11];
            interlace = data[12];
            have_ihdr = true;
            if (comp != 0 || filt != 0) {
                free(raw); free(idat);
                tbn_runtime_error("طريقة ضغط أو ترشيح غير معروفة في PNG",
                                  "أعد حفظ الصورة بـPNG قياسي (compression 0 و filter 0)");
            }
        } else if (memcmp(type, "IDAT", 4) == 0) {
            if (idat_len + clen > idat_cap) {
                size_t ncap = idat_cap ? idat_cap : 65536;
                while (ncap < idat_len + clen) ncap *= 2;
                unsigned char *nb = (unsigned char *)realloc(idat, ncap);
                if (!nb) { free(raw); free(idat); tbn_runtime_error("نفدت الذاكرة", "قلّل حجم الصورة"); }
                idat = nb; idat_cap = ncap;
            }
            memcpy(idat + idat_len, data, clen);
            idat_len += clen;
        } else if (memcmp(type, "IEND", 4) == 0) {
            have_iend = true;
            break;
        }
        pos += 12 + (size_t)clen;
    }
    if (!have_ihdr || !have_iend || idat_len == 0) {
        free(raw); free(idat);
        tbn_runtime_error("ملف PNG ناقص",
                          "الصورة تحتاج ترويسة IHDR وبيانات IDAT ونهاية IEND: أعد حفظها");
    }
    if (width == 0 || height == 0) {
        free(raw); free(idat);
        tbn_runtime_error("أبعاد الصورة صفر", "أعد حفظ الصورة بأبعاد أكبر من صفر");
    }
    if (interlace != 0) {
        free(raw); free(idat);
        tbn_runtime_error("PNG المتشابك غير مدعوم",
                          "احفظ الصورة بلا تشابك (Adam7 off)، فأكثر البرامج تحفظه افتراضيًا");
    }
    if (depth != 8) {
        char msg[256];
        snprintf(msg, sizeof msg, "عمق بتات PNG غير مدعوم: %d", depth);
        free(raw); free(idat);
        tbn_runtime_error(msg, "المدعوم ٨ بتات لكل قناة: حوّل الصورة إلى 8-bit RGB أو RGBA");
    }
    int channels;
    if (ctype == 2) channels = 3;        /* RGB */
    else if (ctype == 6) channels = 4;   /* RGBA */
    else {
        char msg[256];
        snprintf(msg, sizeof msg, "نوع ألوان PNG غير مدعوم: %d", ctype);
        free(raw); free(idat);
        tbn_runtime_error(msg,
            "المدعوم RGB (2) وRGBA (6) بلا لوحة ألوان: حوّل الصورة إلى RGB أو RGBA ٨ بتات");
    }
    unsigned char *flat = NULL;
    size_t flat_len = 0;
    if (!tbn_png_inflate(idat, idat_len, &flat, &flat_len)) {
        free(raw); free(idat);
        tbn_runtime_error("فكّ ضغط بيانات PNG فشل",
                          "الملف تالف أو ليس PNG: أعد تنزيله أو أعد حفظه");
    }
    free(raw); free(idat);
    size_t rowbytes = (size_t)width * (size_t)channels;
    size_t need = ((size_t)height) * (rowbytes + 1);
    if (flat_len < need) {
        free(flat);
        tbn_runtime_error("بيانات PNG أقل من أبعادها",
                          "الملف تالف: عدد بكسلاته لا يطابق عرضه وارتفاعه");
    }
    unsigned char *pix = (unsigned char *)malloc((size_t)height * rowbytes);
    if (!pix) { free(flat); tbn_runtime_error("نفدت الذاكرة", "قلّل حجم الصورة"); }
    for (uint32_t y = 0; y < height; y++) {
        unsigned char *src = flat + (size_t)y * (rowbytes + 1);
        unsigned char filter = src[0];
        const unsigned char *in = src + 1;
        unsigned char *out = pix + (size_t)y * rowbytes;
        const unsigned char *prev = y ? pix + (size_t)(y - 1) * rowbytes : NULL;
        for (size_t x = 0; x < rowbytes; x++) {
            int a = x >= (size_t)channels ? out[x - channels] : 0;
            int b = prev ? prev[x] : 0;
            int c = (prev && x >= (size_t)channels) ? prev[x - channels] : 0;
            unsigned char v = in[x];
            switch (filter) {
            case 0: break;
            case 1: v = (unsigned char)(v + a); break;
            case 2: v = (unsigned char)(v + b); break;
            case 3: v = (unsigned char)(v + ((a + b) >> 1)); break;
            case 4: v = (unsigned char)(v + tbn_png_paeth(a, b, c)); break;
            default:
                free(flat); free(pix);
                {
                    char msg[128];
                    snprintf(msg, sizeof msg, "مرشح سطر PNG غير معروف: %d", (int)filter);
                    tbn_runtime_error(msg, "الملف تالف: مرشح السطر في PNG من ٠ إلى ٤");
                }
            }
            out[x] = v;
        }
    }
    free(flat);
    TbnMap *m = tbn_map_new();
    TbnString *k, *v;
    k = tbn_str_new("العرض"); tbn_map_set(m, k, tbn_val_int((int64_t)width)); tbn_str_release(k);
    k = tbn_str_new("الارتفاع"); tbn_map_set(m, k, tbn_val_int((int64_t)height)); tbn_str_release(k);
    k = tbn_str_new("القنوات"); tbn_map_set(m, k, tbn_val_int(channels)); tbn_str_release(k);
    k = tbn_str_new("البكسلات");
    v = tbn_str_new_len((const char *)pix, (size_t)height * rowbytes);
    tbn_map_set(m, k, tbn_val_str(v));
    tbn_str_release(k);
    tbn_str_release(v);
    free(pix);
    return m;
}
