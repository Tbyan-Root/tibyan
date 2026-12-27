/* ---- تعرف_النص: قراءة نص من صورة (OCR) عبر tesseract الجاهزة في النظام ----
   لا نعيد كتابة محرك OCR. نستدعي libtesseract المثبّتة، وهذه تعريفات واجهتها
   C التي نحتاجها فقط، مطابقة لواجهة 4 و5 المستقرة، فلا نحتاج حزمة تطوير
   (ملف capi.h غير موجود على أكثر الأجهزة، والرابط libtesseract.so.4 موجود).
   الصور المدعومة: PNG (فكّ ضغط zlib ثم unfilter) وPGM/PPM. أما JPEG فغير مدعوم.

   ترتيب النداء مهم: SetImage قبل SetSourceResolution، وإلا حذّرت tesseract
   «Invalid resolution 0 dpi» واستعملت 70، وقلّت الدقة. */
/* zlib بحرس مشترك مع runtime_pdf.c وruntime_tls.c: الملفات تُدمج في وحدة
   ترجمة واحدة، فتصريح واحد يكفي. لا نضمّ zlib.h هنا لأنه يتعارض مع تصريح
   بي_دي_إف لنفس الرموز (z_stream مقابل tbn_zstream)، فنستعمل التصريحات
   المشتركة نفسها، ويُبنى برنامج يجمع OCR وPDF بلا تعارض. */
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

#ifndef TBN_OCR_DECLS
#define TBN_OCR_DECLS
typedef struct TessBaseAPI TessBaseAPI;
TessBaseAPI *TessBaseAPICreate(void);
int TessBaseAPIInit3(TessBaseAPI *api, const char *datapath, const char *language);
void TessBaseAPISetPageSegMode(TessBaseAPI *api, int mode);
void TessBaseAPISetImage(TessBaseAPI *api, const unsigned char *imagedata,
                         int width, int height, int bytes_per_pixel, int bytes_per_line);
void TessBaseAPISetSourceResolution(TessBaseAPI *api, int ppi);
char *TessBaseAPIGetUTF8Text(TessBaseAPI *api);
void TessDeleteText(char *text);
void TessBaseAPIEnd(TessBaseAPI *api);
void TessBaseAPIDelete(TessBaseAPI *api);
#endif

/* صورة رمادية 8 بت: البايت الواحد بكسل */
typedef struct {
    unsigned char *px;
    int w;
    int h;
    int dpi; /* من ترويسة الصورة إن وُجدت، وإلا صفر */
} TbnOcrImage;

static TBN_UNUSED unsigned int tbn_ocr_u32(const unsigned char *p) {
    return ((unsigned int)p[0] << 24) | ((unsigned int)p[1] << 16) |
           ((unsigned int)p[2] << 8) | (unsigned int)p[3];
}

static TBN_UNUSED int tbn_ocr_abs(int v) { return v < 0 ? -v : v; }

/* مرشّح Paeth من مواصفة PNG */
static TBN_UNUSED int tbn_ocr_paeth(int a, int b, int c) {
    int p = a + b - c;
    int pa = tbn_ocr_abs(p - a), pb = tbn_ocr_abs(p - b), pc = tbn_ocr_abs(p - c);
    if (pa <= pb && pa <= pc) return a;
    if (pb <= pc) return b;
    return c;
}

/* ---- PNG: فكّ ضغط IDAT بـzlib، ثم unfilter، ثم تحويل إلى رمادي ---- */
static TBN_UNUSED int tbn_ocr_png(const unsigned char *d, size_t n, TbnOcrImage *out,
                                  const char **why) {
    static const unsigned char sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    if (n < 8 || memcmp(d, sig, 8) != 0) { *why = "ليست PNG"; return -1; }
    size_t pos = 8;
    int w = 0, h = 0, depth = 0, ctype = -1, interlace = 0, dpi = 0;
    static unsigned char palette[256][3];
    int npal = 0;
    unsigned char *idat = NULL;
    size_t idat_len = 0, idat_cap = 0;
    while (pos + 12 <= n) {
        unsigned int len = tbn_ocr_u32(d + pos);
        const unsigned char *type = d + pos + 4;
        const unsigned char *data = d + pos + 8;
        if ((size_t)len > n - pos - 12) { *why = "ملف PNG مقصوص"; goto fail; }
        if (memcmp(type, "IHDR", 4) == 0 && len >= 13) {
            w = (int)tbn_ocr_u32(data);
            h = (int)tbn_ocr_u32(data + 4);
            depth = data[8];
            ctype = data[9];
            interlace = data[12];
            if (data[10] != 0 || data[11] != 0) { *why = "طريقة ضغط PNG غير معروفة"; goto fail; }
        } else if (memcmp(type, "pHYs", 4) == 0 && len >= 9) {
            /* بكسلات لكل متر: نحوّلها إلى dpi، وهي دقة السكانر الحقيقية */
            if (data[8] == 1) {
                unsigned int ppm = tbn_ocr_u32(data);
                dpi = (int)((double)ppm * 0.0254 + 0.5);
            }
        } else if (memcmp(type, "PLTE", 4) == 0) {
            npal = (int)(len / 3);
            if (npal > 256) npal = 256;
            for (int i = 0; i < npal; i++) {
                palette[i][0] = data[i * 3];
                palette[i][1] = data[i * 3 + 1];
                palette[i][2] = data[i * 3 + 2];
            }
        } else if (memcmp(type, "IDAT", 4) == 0) {
            if (idat_len + len > idat_cap) {
                size_t nc = idat_cap ? idat_cap : 65536;
                while (nc < idat_len + len) nc *= 2;
                idat = (unsigned char *)tbn_xrealloc(idat, nc);
                idat_cap = nc;
            }
            memcpy(idat + idat_len, data, len);
            idat_len += len;
        } else if (memcmp(type, "IEND", 4) == 0) {
            break;
        }
        pos += 12 + (size_t)len;
    }
    if (w <= 0 || h <= 0 || ctype < 0) { *why = "ترويسة PNG ناقصة"; goto fail; }
    if (interlace != 0) { *why = "PNG المتشابك (interlaced) غير مدعوم"; goto fail; }
    if (idat_len == 0) { *why = "PNG بلا بيانات صورة"; goto fail; }
    int chan;
    switch (ctype) {
        case 0: chan = 1; break;
        case 2: chan = 3; break;
        case 3: chan = 1; break;
        case 4: chan = 2; break;
        case 6: chan = 4; break;
        default: *why = "نوع ألوان PNG غير مدعوم"; goto fail;
    }
    if (depth != 1 && depth != 2 && depth != 4 && depth != 8 && depth != 16) {
        *why = "عمق بت غير مدعوم في PNG";
        goto fail;
    }
    if (ctype != 0 && ctype != 3 && depth < 8) { *why = "عمق بت غير مدعوم لهذا النوع"; goto fail; }
    if (ctype == 3 && npal == 0) { *why = "PNG بلوحة ألوان بلا جدول"; goto fail; }
    if ((long long)w * h > 200000000LL) { *why = "أبعاد الصورة كبيرة جدًا"; goto fail; }

    size_t stride = ((size_t)w * (size_t)chan * (size_t)depth + 7) / 8;
    size_t rawlen = (stride + 1) * (size_t)h;
    unsigned char *raw = (unsigned char *)tbn_xmalloc(rawlen);
    tbn_zstream zs;
    memset(&zs, 0, sizeof zs);
    if (inflateInit2_(&zs, 15, zlibVersion(), (int)sizeof(tbn_zstream)) != TBN_Z_OK) { free(raw); *why = "تعذّر تهيئة فك الضغط"; goto fail; }
    zs.next_in = idat;
    zs.avail_in = (tbn_zuint)idat_len;
    zs.next_out = raw;
    zs.avail_out = (tbn_zuint)rawlen;
    int irc = inflate(&zs, 4 /* Z_FINISH */);
    size_t got = rawlen - zs.avail_out;
    inflateEnd(&zs);
    if (got < rawlen || (irc != TBN_Z_STREAM_END && irc != TBN_Z_OK)) {
        free(raw);
        *why = "بيانات PNG المضغوطة تالفة";
        goto fail;
    }
    /* unfilter: كل صف يبدأ ببايت المرشّح */
    size_t bpp = ((size_t)chan * (size_t)depth + 7) / 8;
    if (bpp == 0) bpp = 1;
    const unsigned char *prev = NULL;
    for (int y = 0; y < h; y++) {
        unsigned char *row = raw + (size_t)y * (stride + 1);
        int filt = row[0];
        unsigned char *cur = row + 1;
        for (size_t i = 0; i < stride; i++) {
            int a = i >= bpp ? cur[i - bpp] : 0;
            int b = prev ? prev[i] : 0;
            int c = (prev && i >= bpp) ? prev[i - bpp] : 0;
            switch (filt) {
                case 0: break;
                case 1: cur[i] = (unsigned char)(cur[i] + a); break;
                case 2: cur[i] = (unsigned char)(cur[i] + b); break;
                case 3: cur[i] = (unsigned char)(cur[i] + ((a + b) >> 1)); break;
                case 4: cur[i] = (unsigned char)(cur[i] + tbn_ocr_paeth(a, b, c)); break;
                default: free(raw); *why = "مرشّح صف غير معروف في PNG"; goto fail;
            }
        }
        prev = cur;
    }
    unsigned char *px = (unsigned char *)tbn_xmalloc((size_t)w * (size_t)h);
    for (int y = 0; y < h; y++) {
        const unsigned char *cur = raw + (size_t)y * (stride + 1) + 1;
        for (int x = 0; x < w; x++) {
            int v = 0;
            if (depth == 16) {
                const unsigned char *p = cur + (size_t)x * chan * 2;
                if (ctype == 0 || ctype == 4) v = p[0];
                else if (ctype == 2 || ctype == 6) v = (77 * p[0] + 150 * p[2] + 29 * p[4]) / 256;
                else v = p[0];
            } else if (depth == 8) {
                const unsigned char *p = cur + (size_t)x * chan;
                if (ctype == 0 || ctype == 4) v = p[0];
                else if (ctype == 2 || ctype == 6) v = (77 * p[0] + 150 * p[1] + 29 * p[2]) / 256;
                else {
                    int idx = p[0];
                    if (idx >= npal) idx = npal - 1;
                    v = (77 * palette[idx][0] + 150 * palette[idx][1] + 29 * palette[idx][2]) / 256;
                }
            } else {
                size_t bit = (size_t)x * (size_t)depth;
                int shift = 8 - depth - (int)(bit % 8);
                int idx = (cur[bit / 8] >> shift) & ((1 << depth) - 1);
                if (ctype == 3) {
                    if (idx >= npal) idx = npal - 1;
                    v = (77 * palette[idx][0] + 150 * palette[idx][1] + 29 * palette[idx][2]) / 256;
                } else {
                    v = idx * 255 / ((1 << depth) - 1);
                }
            }
            px[(size_t)y * (size_t)w + (size_t)x] = (unsigned char)v;
        }
    }
    free(raw);
    free(idat);
    out->px = px;
    out->w = w;
    out->h = h;
    out->dpi = dpi;
    return 0;
fail:
    free(idat);
    return -1;
}

/* ---- PGM/PPM: P5 رمادي وP6 ملوّن، بترويسة نصية ---- */
static TBN_UNUSED int tbn_ocr_pnm(const unsigned char *d, size_t n, TbnOcrImage *out,
                                  const char **why) {
    size_t i = 0;
    if (n < 2 || d[0] != 'P' || (d[1] != '5' && d[1] != '6')) { *why = "ليست PGM/PPM"; return -1; }
    int chan = d[1] == '6' ? 3 : 1;
    i = 2;
    int vals[3] = {0, 0, 0};
    int got = 0;
    while (got < 3) {
        while (i < n && (d[i] == ' ' || d[i] == '\t' || d[i] == '\n' || d[i] == '\r')) i++;
        if (i < n && d[i] == '#') {
            while (i < n && d[i] != '\n') i++;
            continue;
        }
        if (i >= n) { *why = "ترويسة PGM ناقصة"; return -1; }
        int v = 0;
        size_t start = i;
        while (i < n && d[i] >= '0' && d[i] <= '9') { v = v * 10 + (d[i] - '0'); i++; }
        if (i == start) { *why = "ترويسة PGM غير صحيحة"; return -1; }
        vals[got++] = v;
    }
    while (i < n && (d[i] == ' ' || d[i] == '\t' || d[i] == '\n' || d[i] == '\r')) i++;
    int w = vals[0], h = vals[1], maxv = vals[2];
    if (w <= 0 || h <= 0 || maxv <= 0 || maxv > 65535) { *why = "أبعاد PGM غير صحيحة"; return -1; }
    int bytes = maxv > 255 ? 2 : 1;
    size_t need = (size_t)w * (size_t)h * (size_t)chan * (size_t)bytes;
    if (n - i < need) { *why = "بيانات PGM مقصوصة"; return -1; }
    unsigned char *px = (unsigned char *)tbn_xmalloc((size_t)w * (size_t)h);
    const unsigned char *src = d + i;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            size_t base = ((size_t)y * (size_t)w + (size_t)x) * (size_t)chan * (size_t)bytes;
            int v;
            if (chan == 1) {
                v = bytes == 2 ? src[base] : src[base] * 255 / maxv;
            } else {
                int r = bytes == 2 ? src[base] : src[base] * 255 / maxv;
                int g = bytes == 2 ? src[base + 2] : src[base + 1] * 255 / maxv;
                int b = bytes == 2 ? src[base + 4] : src[base + 2] * 255 / maxv;
                v = (77 * r + 150 * g + 29 * b) / 256;
            }
            px[(size_t)y * (size_t)w + (size_t)x] = (unsigned char)v;
        }
    }
    out->px = px;
    out->w = w;
    out->h = h;
    out->dpi = 0;
    return 0;
}

static TBN_UNUSED int tbn_ocr_decode(const unsigned char *d, size_t n, TbnOcrImage *out,
                                     const char **why) {
    static const unsigned char sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    if (n >= 8 && memcmp(d, sig, 8) == 0) return tbn_ocr_png(d, n, out, why);
    if (n >= 2 && d[0] == 'P' && (d[1] == '5' || d[1] == '6')) return tbn_ocr_pnm(d, n, out, why);
    if (n >= 3 && d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF) {
        *why = "JPEG غير مدعوم";
        return -1;
    }
    if (n >= 2 && d[0] == 'B' && d[1] == 'M') { *why = "BMP غير مدعوم"; return -1; }
    *why = "صيغة الصورة غير معروفة";
    return -1;
}

/* ---- محرّك tesseract: نُهيّئه مرة لكل (مجلد بيانات، لغة) ونعيد استخدامه ----
   التهيئة تكلّف نحو ثانية، فإعادة استخدامها تجعل قراءة عدة صفحات أسرع كثيرًا. */
#define TBN_OCR_SLOTS 4
static TessBaseAPI *tbn_ocr_apis[TBN_OCR_SLOTS];
static char tbn_ocr_dps[TBN_OCR_SLOTS][512];
static char tbn_ocr_langs[TBN_OCR_SLOTS][64];
static int tbn_ocr_api_count = 0;

/* tesseract لا ينسخ الصورة: يحتفظ بمؤشر المخزن الذي نعطيه، فلو حرّرناه قبل أن
   يفرغ المحرّك منه قرأ ذاكرة محرّرة. نُبقي آخر صورة حيّة، ونحرّرها بعد أن
   يستبدلها المحرّك بصورة جديدة أو عند خروج البرنامج بعد إغلاق المحرّك. */
static unsigned char *tbn_ocr_live_px = NULL;

/* إغلاق المحرّكات عند خروج البرنامج: بدونه تشكو tesseract من تسريب ذاكرتها */
static void tbn_ocr_shutdown(void) {
    for (int i = 0; i < tbn_ocr_api_count; i++) {
        if (!tbn_ocr_apis[i]) continue;
        TessBaseAPIEnd(tbn_ocr_apis[i]);
        TessBaseAPIDelete(tbn_ocr_apis[i]);
        tbn_ocr_apis[i] = NULL;
    }
    tbn_ocr_api_count = 0;
    free(tbn_ocr_live_px);
    tbn_ocr_live_px = NULL;
}

static TBN_UNUSED TessBaseAPI *tbn_ocr_engine(const char *dp, const char *lang) {
    for (int i = 0; i < tbn_ocr_api_count; i++)
        if (strcmp(tbn_ocr_dps[i], dp) == 0 && strcmp(tbn_ocr_langs[i], lang) == 0)
            return tbn_ocr_apis[i];
    TessBaseAPI *api = TessBaseAPICreate();
    if (!api) return NULL;
    if (TessBaseAPIInit3(api, dp[0] ? dp : NULL, lang) != 0) {
        TessBaseAPIDelete(api);
        return NULL;
    }
    /* نسجّل الإغلاق بعد التهيئة لا قبلها: tesseract ينشئ ذاكرة مؤقتة ثابتة أثناء
       التهيئة، وتسجيلنا بعدها يجعل إغلاقنا يسبق إغلاقها، فلا تشكو من تسريب. */
    static bool tbn_ocr_hooked = false;
    if (!tbn_ocr_hooked) {
        atexit(tbn_ocr_shutdown);
        tbn_ocr_hooked = true;
    }
    TessBaseAPISetPageSegMode(api, 3); /* 3 = صفحة كاملة تلقائيًا */
    int slot;
    if (tbn_ocr_api_count < TBN_OCR_SLOTS) {
        slot = tbn_ocr_api_count++;
    } else {
        slot = 0;
        TessBaseAPIEnd(tbn_ocr_apis[slot]);
        TessBaseAPIDelete(tbn_ocr_apis[slot]);
    }
    tbn_ocr_apis[slot] = api;
    snprintf(tbn_ocr_dps[slot], sizeof tbn_ocr_dps[slot], "%s", dp);
    snprintf(tbn_ocr_langs[slot], sizeof tbn_ocr_langs[slot], "%s", lang);
    return api;
}

/* ---- الواجهة: مسار صورة، لغة، مجلد بيانات اللغة، دقة الصورة ---- */
static TBN_UNUSED TbnString *tbn_ocr_read(TbnString *path, TbnString *lang,
                                          TbnString *datapath, int64_t dpi) {
    if (!path || !lang || !datapath) tbn_null_error();
    if (path->len == 0)
        tbn_runtime_error("لم يُعطَ مسار صورة",
                          "مرّر مسار ملف صورة: اقرأ_نص_صورة(\"صفحة.png\")");
    if (lang->len == 0)
        tbn_runtime_error("لم تُعطَ لغة للقراءة",
                          "مرّر \"عربي\" أو \"إنجليزي\"، أو استخدم اقرأ_نص_صورة بلا لغة");
    FILE *f = fopen(path->data, "rb");
    if (!f)
        tbn_runtime_error("لا يوجد ملف صورة في هذا المسار",
                          "تأكد من المسار، أو افحص وجوده بـ وجود_ملف قبل القراءة");
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); tbn_runtime_error("تعذّرت قراءة الملف", "تأكد أن الملف صورة عادية يمكن قراءتها"); }
    long sz = ftell(f);
    if (sz <= 0) { fclose(f); tbn_runtime_error("ملف الصورة فارغ", "اختر صورة فيها محتوى"); }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); tbn_runtime_error("تعذّرت قراءة الملف", "تأكد أن الملف صورة عادية يمكن قراءتها"); }
    unsigned char *buf = (unsigned char *)tbn_xmalloc((size_t)sz);
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        fclose(f);
        free(buf);
        tbn_runtime_error("تعذّرت قراءة ملف الصورة كاملًا", "تأكد أن الملف غير مقصوص ولا يقرأه برنامج آخر");
    }
    fclose(f);

    TbnOcrImage img = {NULL, 0, 0, 0};
    const char *why = "";
    if (tbn_ocr_decode(buf, (size_t)sz, &img, &why) != 0) {
        free(buf);
        tbn_runtime_error(why[0] ? why : "صورة غير مدعومة",
                          "المدعوم: PNG وPGM/PPM. حوّل الصورة إلى PNG (مثلًا pdftoppm -png) ثم أعد المحاولة");
    }
    free(buf);

    /* دقة الصورة مهمة لدقة القراءة: نأخذها من ترويسة الصورة إن لم يحدّدها المستخدم */
    if (dpi < 70) dpi = img.dpi >= 70 ? img.dpi : 300;
    if (dpi > 1200) dpi = 1200;
    TessBaseAPI *api = tbn_ocr_engine(datapath->data, lang->data);
    if (!api && datapath->len > 0)
        api = tbn_ocr_engine("", lang->data); /* جرّب مسار tesseract الافتراضي */
    if (!api) {
        free(img.px);
        char fix[1024];
        snprintf(fix, sizeof fix,
                 "ثبّت ملف اللغة «%s»: نزّل %s.traineddata من "
                 "https://github.com/tesseract-ocr/tessdata وضعه في مجلد tessdata "
                 "بجوار برنامجك، أو اضبط TESSDATA_PREFIX على مجلده",
                 lang->data, lang->data);
        tbn_runtime_error("tesseract لم يجد ملف اللغة المطلوب", fix);
    }
    TessBaseAPISetImage(api, img.px, img.w, img.h, 1, img.w);
    TessBaseAPISetSourceResolution(api, (int)dpi);
    /* الصورة السابقة صارت غير مستخدمة الآن، فنحرّرها ونُبقي الجديدة */
    free(tbn_ocr_live_px);
    tbn_ocr_live_px = img.px;
    char *text = TessBaseAPIGetUTF8Text(api);
    if (!text)
        tbn_runtime_error("tesseract لم يُرجع نصًا",
                          "تأكد أن الصورة فيها نص واضح، وأن ملف اللغة سليم");
    TbnString *res = tbn_str_new(text);
    TessDeleteText(text);
    return res;
}
