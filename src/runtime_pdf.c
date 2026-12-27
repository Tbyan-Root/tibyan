/* ---- بي_دي_إف: قراءة ملفات PDF الرقمية (نصها جواها، لا سكانر) ----
   الضغط في PDF هو Flate، ونستخدم zlib الجاهزة في النظام بدل كتابة فكّاك ضغط،
   فهذا الملف يُحقن في البرنامج فقط عند استيراد مكتبة «بي_دي_إف». */
#include <zlib.h>

/* فك ضغط بيانات Flate (zlib أو deflate خام) إلى نص بايتي */
static TBN_UNUSED TbnString *tbn_flate_decode(TbnString *in) {
    if (!in) tbn_null_error();
    z_stream zs;
    memset(&zs, 0, sizeof zs);
    /* 15 + 32: يقبل رأس zlib أو deflate خام تلقائيًا */
    if (inflateInit2(&zs, 15 + 32) != Z_OK)
        tbn_runtime_error("تعذّر تهيئة فك الضغط", "تأكد من تثبيت zlib");
    size_t cap = in->len * 4 + 1024;
    unsigned char *out = (unsigned char *)tbn_xmalloc(cap);
    size_t len = 0;
    zs.next_in = (Bytef *)in->data;
    zs.avail_in = (uInt)in->len;
    for (;;) {
        if (len == cap) {
            cap *= 2;
            out = (unsigned char *)tbn_xrealloc(out, cap);
        }
        zs.next_out = out + len;
        zs.avail_out = (uInt)(cap - len);
        int rc = inflate(&zs, Z_NO_FLUSH);
        len = cap - zs.avail_out;
        if (rc == Z_STREAM_END) break;
        if (rc == Z_OK || rc == Z_BUF_ERROR) {
            if (zs.avail_in == 0 && rc == Z_BUF_ERROR) break;
            continue;
        }
        inflateEnd(&zs);
        free(out);
        tbn_runtime_error("بيانات مضغوطة تالفة في الملف", "تأكد أن الملف PDF سليم وغير مقصوص");
    }
    inflateEnd(&zs);
    TbnString *res = tbn_str_new_len((const char *)out, len);
    free(out);
    return res;
}
