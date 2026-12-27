#include "stdlib.h"
#include "lexer.h"
#include <string.h>


/* ٩ مكتبات قياسية: نظام، ملفات، نصوص، مجموعات، شبكة، بيانات، تشفير، وقت، حساب
   ٣ مكتبات رسمية: رياضيات (٨ وحدات)، رسوميات، واجهات */
static const char *LIBS[] = {
    "نظام", "ملفات", "نصوص", "مجموعات", "شبكة", "بيانات", "تشفير", "وقت", "حساب",
    "رياضيات", "رسوميات", "واجهات", "ويب", "خادم", "مقبس_ويب", "تخزين", "قاعدة", "خيوط", "بي_دي_إف", "تعرف_النص",
    "متعدد_الأجزاء", "توجيه", "كوكيز", "جلسات", "ملفات_ثابتة", "اختبار",
    "بايتات", "صور", NULL
};

bool tibyan_is_stdlib(const char *name) {
    for (int i = 0; LIBS[i]; i++)
        if (tibyan_name_eq(LIBS[i], name)) return true;
    return false;
}

#define B(lib, name, csym, ret, ...) \
    { lib, name, csym, ret, { __VA_ARGS__ }, \
      (int)(sizeof((Type[]){ __VA_ARGS__ }) / sizeof(Type)) }
#define B0(lib, name, csym, ret) { lib, name, csym, ret, { TY_UNKNOWN }, 0 }

static const Builtin BUILTINS[] = {
    /* دائمًا متاحة */
    B0(NULL, "ذاكرة_حية", "tbn_live_objects", TY_INT),
    B0(NULL, "اقرأ", "tbn_read_line", TY_STRING),
    /* موضع النداء ونوع القيمة: يحتاجهما إطار الاختبار ليقول من أين فشل
       التوقّع وما نوع القيمة التي وصلت */
    B0(NULL, "سطر_النداء", "tbn_caller_line", TY_INT),
    B0(NULL, "ملف_النداء", "tbn_caller_file", TY_STRING),
    B(NULL, "نوع_القيمة", "tbn_value_type_name", TY_STRING, TY_ANY),
    B(NULL, "تأكد", "tbn_assert", TY_VOID, TY_BOOL, TY_STRING),
    B(NULL, "تحويل_نص", "tbn_value_to_str", TY_STRING, TY_ANY),
    B(NULL, "حد_عمق_النداء", "tbn_set_max_call_depth", TY_INT, TY_INT),
    B0(NULL, "أرقام_عربية", "tbn_digits_arabic", TY_VOID),
    B0(NULL, "أرقام_غربية", "tbn_digits_western", TY_VOID),
    /* نظام */
    B0("نظام", "وسائط", "tbn_sys_args", TY_LIST),
    B("نظام", "بيئة", "tbn_sys_env", TY_STRING, TY_STRING),
    B("نظام", "تشغيل", "tbn_sys_run", TY_INT, TY_STRING),
    B("نظام", "خروج", "tbn_sys_exit", TY_VOID, TY_INT),
    B0("نظام", "مجلد_حالي", "tbn_sys_cwd", TY_STRING),
    B("نظام", "نوم", "tbn_sleep_ms", TY_VOID, TY_INT),
    /* ملفات */
    B("ملفات", "قراءة_ملف", "tbn_file_read", TY_STRING, TY_STRING),
    B("ملفات", "كتابة_ملف", "tbn_file_write", TY_BOOL, TY_STRING, TY_STRING),
    B("ملفات", "وجود_ملف", "tbn_file_exists", TY_BOOL, TY_STRING),
    B("ملفات", "حذف_ملف", "tbn_file_delete", TY_BOOL, TY_STRING),
    B("ملفات", "إلحاق_ملف", "tbn_file_append", TY_BOOL, TY_STRING, TY_STRING),
    B("ملفات", "أنشئ_مجلد", "tbn_dir_make", TY_BOOL, TY_STRING),
    B("ملفات", "انقل_ملف", "tbn_file_move", TY_BOOL, TY_STRING, TY_STRING),
    B("ملفات", "قائمة_ملفات", "tbn_dir_list", TY_LIST, TY_STRING),
    B("ملفات", "هل_مجلد", "tbn_path_is_dir", TY_BOOL, TY_STRING),
    /* قراءة بتيار: للملفات الكبيرة التي لا تُحمَّل كاملة في الذاكرة */
    B("ملفات", "فتح_ملف_للقراءة", "tbn_file_open_read", TY_INT, TY_STRING),
    B("ملفات", "اقرأ_سطر_من_ملف", "tbn_file_read_line", TY_STRING, TY_INT),
    B("ملفات", "هل_انتهى_ملف", "tbn_file_eof", TY_BOOL, TY_INT),
    B("ملفات", "أغلق_ملف", "tbn_file_close_read", TY_BOOL, TY_INT),
    /* نصوص */
    B("نصوص", "طول_نص", "tbn_str_len", TY_INT, TY_STRING),
    B("نصوص", "طول_بايتات", "tbn_str_bytes", TY_INT, TY_STRING),
    B("نصوص", "جزء_نص", "tbn_str_sub", TY_STRING, TY_STRING, TY_INT, TY_INT),
    B("نصوص", "يحتوي_نص", "tbn_str_contains", TY_BOOL, TY_STRING, TY_STRING),
    B("نصوص", "استبدال_نص", "tbn_str_replace", TY_STRING, TY_STRING, TY_STRING, TY_STRING),
    B("نصوص", "تقسيم_نص", "tbn_str_split", TY_LIST, TY_STRING, TY_STRING),
    B("نصوص", "رقم_إلى_نص", "tbn_num_to_str", TY_STRING, TY_DOUBLE),
    B("نصوص", "صحيح_إلى_نص", "tbn_int_to_str", TY_STRING, TY_INT),
    B("نصوص", "نص_إلى_رقم", "tbn_str_to_num", TY_DOUBLE, TY_STRING),
    B("نصوص", "نص_إلى_صحيح", "tbn_str_to_int", TY_INT, TY_STRING),
    B("نصوص", "حروف_كبيرة", "tbn_str_upper", TY_STRING, TY_STRING),
    B("نصوص", "حروف_صغيرة", "tbn_str_lower", TY_STRING, TY_STRING),
    B("نصوص", "قص_نص", "tbn_str_trim", TY_STRING, TY_STRING),
    /* مجموعات */
    B("مجموعات", "طول_قائمة", "tbn_list_len", TY_INT, TY_LIST),
    B("مجموعات", "أضف", "tbn_list_push", TY_VOID, TY_LIST, TY_ANY),
    B("مجموعات", "احذف_أخير", "tbn_list_pop", TY_ANY, TY_LIST),
    B("مجموعات", "احذف_من_قائمة", "tbn_list_remove", TY_BOOL, TY_LIST, TY_ANY),
    B("مجموعات", "يحتوي_قائمة", "tbn_list_contains", TY_BOOL, TY_LIST, TY_ANY),
    B("مجموعات", "عكس_قائمة", "tbn_list_reverse", TY_LIST, TY_LIST),
    B("مجموعات", "فرز_قائمة", "tbn_list_sort", TY_LIST, TY_LIST),
    B("مجموعات", "دمج_قائمة", "tbn_list_join", TY_STRING, TY_LIST, TY_STRING),
    B("مجموعات", "طول_قاموس", "tbn_map_len", TY_INT, TY_MAP),
    B("مجموعات", "مفاتيح_قاموس", "tbn_map_keys", TY_LIST, TY_MAP),
    B("مجموعات", "يحتوي_قاموس", "tbn_map_contains", TY_BOOL, TY_MAP, TY_STRING),
    B("مجموعات", "قيمة_قاموس", "tbn_map_get", TY_ANY, TY_MAP, TY_STRING),
    B("مجموعات", "احذف_قاموس", "tbn_map_delete", TY_BOOL, TY_MAP, TY_STRING),
    /* شبكة */
    B("شبكة", "جلب_رابط", "tbn_net_get", TY_STRING, TY_STRING),
    B("شبكة", "شبكة_طلب", "tbn_net_fetch", TY_MAP, TY_STRING, TY_STRING, TY_MAP, TY_STRING, TY_INT, TY_BOOL),
    B("شبكة", "شبكة_ثقة_جذر", "tbn_net_trust", TY_VOID, TY_STRING),
    B("شبكة", "شبكة_ابدأ_مؤمّن", "tbn_tls_server_begin", TY_INT, TY_INT, TY_STRING, TY_STRING),
    B("شبكة", "شبكة_اقبل_مؤمّن", "tbn_tls_server_accept", TY_INT, TY_INT),
    B("شبكة", "شبكة_اتصل_مؤمّن", "tbn_tls_connect", TY_INT, TY_STRING, TY_INT),
    B("شبكة", "فك_ترميز_رابط", "tbn_url_decode", TY_STRING, TY_STRING),
    B("شبكة", "ترميز_رابط", "tbn_url_encode", TY_STRING, TY_STRING),
    B("شبكة", "افتح_منفذ", "tbn_sock_listen", TY_INT, TY_INT),
    B("شبكة", "منفذ_المقبس", "tbn_sock_port", TY_INT, TY_INT),
    B("شبكة", "انتظر_اتصال", "tbn_sock_accept", TY_INT, TY_INT),
    B("شبكة", "اتصل_بمنفذ", "tbn_sock_connect", TY_INT, TY_STRING, TY_INT),
    B("شبكة", "أرسل_نص", "tbn_sock_send", TY_BOOL, TY_INT, TY_STRING),
    B("شبكة", "أرسل_بايتات", "tbn_sock_send_raw", TY_BOOL, TY_INT, TY_STRING),
    B("شبكة", "استقبل_نص", "tbn_sock_recv", TY_STRING, TY_INT),
    B("شبكة", "استقبل_بايتات", "tbn_sock_recv_n", TY_STRING, TY_INT, TY_INT),
    B("شبكة", "أغلق_مقبس", "tbn_sock_close", TY_VOID, TY_INT),
    B("شبكة", "انتظر_جاهز", "tbn_sock_poll", TY_LIST, TY_LIST, TY_INT),
    B("شبكة", "شبكة_مهلة_مقبس", "tbn_sock_set_timeout", TY_VOID, TY_INT, TY_INT),
    B("شبكة", "شبكة_اقرأ_سطر", "tbn_sock_read_line", TY_MAP, TY_INT),
    B("شبكة", "شبكة_وضع_التقطيع", "tbn_sock_chunked", TY_VOID, TY_INT, TY_BOOL),
    B("شبكة", "شبكة_افتح_udp", "tbn_sock_udp_open", TY_INT, TY_INT),
    B("شبكة", "شبكة_أرسل_udp", "tbn_sock_udp_send", TY_BOOL, TY_INT, TY_STRING, TY_INT, TY_STRING),
    B("شبكة", "شبكة_استقبل_udp", "tbn_sock_udp_recv", TY_MAP, TY_INT, TY_INT),
    B("شبكة", "شبكة_حل_اسم", "tbn_net_resolve", TY_LIST, TY_STRING),
    B("شبكة", "شبكة_حل_عكسي", "tbn_net_resolve_reverse", TY_STRING, TY_STRING),
    /* بيانات */
    B("بيانات", "جيسون_قيمة", "tbn_json_get", TY_ANY, TY_STRING, TY_STRING),
    B("بيانات", "جيسون_تحليل", "tbn_json_parse", TY_ANY, TY_STRING),
    B("بيانات", "جيسون_توليد", "tbn_json_stringify", TY_STRING, TY_ANY),
    B("بيانات", "جيسون_سليم", "tbn_json_valid", TY_BOOL, TY_STRING),
    B("بيانات", "جيسون_مفتاح", "tbn_json_key", TY_ANY, TY_ANY, TY_STRING),
    B("بيانات", "جيسون_عنصر", "tbn_json_index", TY_ANY, TY_ANY, TY_INT),
    B("بيانات", "جيسون_طول", "tbn_json_len", TY_INT, TY_ANY),
    B("بيانات", "جيسون_فيه", "tbn_json_has", TY_BOOL, TY_ANY, TY_STRING),
    B("بيانات", "جيسون_نص", "tbn_json_escape", TY_STRING, TY_STRING),
    /* قاعدة: SQLite الجاهزة تحت السطح */
    B("قاعدة", "قاعدة_افتح", "tbn_db_open", TY_INT, TY_STRING),
    B("قاعدة", "قاعدة_أغلق", "tbn_db_close", TY_BOOL, TY_INT),
    B("قاعدة", "قاعدة_نفّذ", "tbn_db_exec", TY_BOOL, TY_INT, TY_STRING),
    B("قاعدة", "قاعدة_شغّل", "tbn_db_run", TY_BOOL, TY_INT, TY_STRING, TY_LIST),
    B("قاعدة", "قاعدة_استعلم", "tbn_db_query", TY_LIST, TY_INT, TY_STRING, TY_LIST),
    B("قاعدة", "قاعدة_صف", "tbn_db_query_one", TY_ANY, TY_INT, TY_STRING, TY_LIST),
    B("قاعدة", "قاعدة_آخر_معرّف", "tbn_db_last_id", TY_INT, TY_INT),
    B("قاعدة", "قاعدة_التغييرات", "tbn_db_changes", TY_INT, TY_INT),
    B("قاعدة", "قاعدة_خطأ", "tbn_db_error_of", TY_STRING, TY_INT),
    B0("قاعدة", "قاعدة_إصدار", "tbn_db_version", TY_STRING),
    /* بي_دي_إف: بدائيات بايتات الملف وفكّ الضغط، والتحليل كله بتبيان فوقها */
    B("بي_دي_إف", "اقرأ_بايتات", "tbn_pdf_read_bytes", TY_STRING, TY_STRING),
    B("بي_دي_إف", "بايت_عند", "tbn_pdf_byte_at", TY_INT, TY_STRING, TY_INT),
    B("بي_دي_إف", "مقطع_بايتات", "tbn_pdf_slice", TY_STRING, TY_STRING, TY_INT, TY_INT),
    B("بي_دي_إف", "بحث_بايتات", "tbn_pdf_find", TY_INT, TY_STRING, TY_STRING, TY_INT),
    B("بي_دي_إف", "بحث_عكسي", "tbn_pdf_rfind", TY_INT, TY_STRING, TY_STRING, TY_INT),
    B("بي_دي_إف", "حد_بايتات", "tbn_pdf_span", TY_INT, TY_STRING, TY_INT, TY_STRING),
    B("بي_دي_إف", "فك_ضغط", "tbn_pdf_inflate", TY_STRING, TY_STRING),
    B("بي_دي_إف", "نقطة_نص", "tbn_pdf_codepoint", TY_STRING, TY_INT),
    B("بي_دي_إف", "بايت_نص", "tbn_pdf_byte_string", TY_STRING, TY_INT),
    B("بي_دي_إف", "مقارنة_بايتات", "tbn_pdf_compare", TY_INT, TY_STRING, TY_STRING),
    B("بي_دي_إف", "يبدأ_ب", "tbn_pdf_starts", TY_BOOL, TY_STRING, TY_STRING),
    /* تعرف_النص: OCR عبر tesseract الجاهزة */
    B("تعرف_النص", "نص_من_صورة", "tbn_ocr_read", TY_STRING,
      TY_STRING, TY_STRING, TY_STRING, TY_INT),
    /* خيوط */
    B("خيوط", "خيط_شغّل", "tbn_thread_spawn", TY_INT, TY_STRING),
    B("خيوط", "خيط_انتظر", "tbn_thread_join", TY_BOOL, TY_INT),
    B0("خيوط", "عدد_الأنوية", "tbn_thread_cores", TY_INT),
    B0("خيوط", "قناة_جديدة", "tbn_queue_new", TY_INT),
    B("خيوط", "قناة_أرسل", "tbn_queue_send", TY_BOOL, TY_INT, TY_STRING),
    B("خيوط", "قناة_استقبل", "tbn_queue_recv", TY_STRING, TY_INT),
    B("خيوط", "قناة_أغلق", "tbn_queue_close", TY_BOOL, TY_INT),
    B("بيانات", "سطر_بيانات", "tbn_csv_line", TY_LIST, TY_STRING),
    /* بايتات: الأعداد ↔ بايتات بترتيب معلوم، لملفات CAD والصور */
    B("بايتات", "بايتات_من_عدد", "tbn_bytes_from_int", TY_STRING, TY_INT, TY_INT, TY_STRING),
    B("بايتات", "عدد_من_بايتات", "tbn_int_from_bytes", TY_INT, TY_STRING, TY_INT, TY_INT, TY_STRING),
    B("بايتات", "بايتات_من_عشري", "tbn_bytes_from_double", TY_STRING, TY_DOUBLE, TY_INT, TY_STRING),
    B("بايتات", "عشري_من_بايتات", "tbn_double_from_bytes", TY_DOUBLE, TY_STRING, TY_INT, TY_INT, TY_STRING),
    /* صور: فكّ PNG إلى بكسلات فوق فكّ الضغط */
    B("صور", "فك_png", "tbn_png_decode", TY_MAP, TY_STRING),
    /* تشفير */
    B("تشفير", "بصمة_شا256", "tbn_sha256_hex", TY_STRING, TY_STRING),
    B("تشفير", "عشوائي_آمن", "tbn_random_hex", TY_STRING, TY_INT),
    B("تشفير", "ترميز_قاعدة64", "tbn_base64_encode", TY_STRING, TY_STRING),
    B("تشفير", "فك_قاعدة64", "tbn_base64_decode", TY_STRING, TY_STRING),
    /* وقت */
    B0("وقت", "الآن", "tbn_time_now", TY_INT),
    B0("وقت", "الآن_مللي", "tbn_now_ms", TY_INT),
    B0("وقت", "وقت_نص", "tbn_time_text", TY_STRING),
    B("وقت", "نوم_وقت", "tbn_sleep_ms", TY_VOID, TY_INT),
    /* حساب */
    B("حساب", "جذر", "tbn_math_sqrt", TY_DOUBLE, TY_DOUBLE),
    B("حساب", "مطلق", "tbn_math_abs", TY_DOUBLE, TY_DOUBLE),
    B("حساب", "مطلق_صحيح", "tbn_math_abs_i", TY_INT, TY_INT),
    B("حساب", "تقريب", "tbn_math_round", TY_INT, TY_DOUBLE),
    B("حساب", "أرضية", "tbn_math_floor", TY_INT, TY_DOUBLE),
    B("حساب", "سقف", "tbn_math_ceil", TY_INT, TY_DOUBLE),
    B("حساب", "أكبر_عدد", "tbn_math_max", TY_DOUBLE, TY_DOUBLE, TY_DOUBLE),
    B("حساب", "أصغر_عدد", "tbn_math_min", TY_DOUBLE, TY_DOUBLE, TY_DOUBLE),
    B("حساب", "عشوائي", "tbn_math_random", TY_DOUBLE, TY_DOUBLE, TY_DOUBLE),
    /* رياضيات — ٨ وحدات: ثوابت، مثلثات، لوغاريتمات، هندسة، إحصاء، جبر، تحليل، متجهات */
    B0("رياضيات", "ثابت_ط", "tbn_const_pi", TY_DOUBLE),
    B0("رياضيات", "ثابت_هـ", "tbn_const_e", TY_DOUBLE),
    B("رياضيات", "جا", "tbn_math_sin", TY_DOUBLE, TY_DOUBLE),
    B("رياضيات", "جتا", "tbn_math_cos", TY_DOUBLE, TY_DOUBLE),
    B("رياضيات", "ظا", "tbn_math_tan", TY_DOUBLE, TY_DOUBLE),
    B("رياضيات", "معكوس_جا", "tbn_math_asin", TY_DOUBLE, TY_DOUBLE),
    B("رياضيات", "معكوس_جتا", "tbn_math_acos", TY_DOUBLE, TY_DOUBLE),
    B("رياضيات", "معكوس_ظا", "tbn_math_atan", TY_DOUBLE, TY_DOUBLE),
    B("رياضيات", "ظا_٢", "tbn_math_atan2", TY_DOUBLE, TY_DOUBLE, TY_DOUBLE),
    B("رياضيات", "لو_طبيعي", "tbn_math_ln", TY_DOUBLE, TY_DOUBLE),
    B("رياضيات", "لو_عشري", "tbn_math_log10", TY_DOUBLE, TY_DOUBLE),
    B("رياضيات", "مساحة_دائرة", "tbn_geo_circle_area", TY_DOUBLE, TY_DOUBLE),
    B("رياضيات", "محيط_دائرة", "tbn_geo_circle_circ", TY_DOUBLE, TY_DOUBLE),
    B("رياضيات", "مسافة_نقطتين", "tbn_geo_dist", TY_DOUBLE, TY_DOUBLE, TY_DOUBLE, TY_DOUBLE, TY_DOUBLE),
    B("رياضيات", "متوسط", "tbn_stat_mean", TY_DOUBLE, TY_LIST),
    B("رياضيات", "انحراف_معياري", "tbn_stat_std", TY_DOUBLE, TY_LIST),
    B("رياضيات", "مجموع_قائمة", "tbn_stat_sum", TY_DOUBLE, TY_LIST),
    B("رياضيات", "محدد_ثنائي", "tbn_alg_det2", TY_DOUBLE, TY_DOUBLE, TY_DOUBLE, TY_DOUBLE, TY_DOUBLE),
    B("رياضيات", "حل_تربيعية", "tbn_alg_quad", TY_LIST, TY_DOUBLE, TY_DOUBLE, TY_DOUBLE),
    B("رياضيات", "ضرب_قياسي", "tbn_vec_dot", TY_DOUBLE, TY_LIST, TY_LIST),
    B("رياضيات", "طول_متجه", "tbn_vec_len", TY_DOUBLE, TY_LIST),
    /* رسوميات — لوحة نقطية تُحفظ PPM */
    B("رسوميات", "رسم_جديد", "tbn_gfx_new", TY_VOID, TY_INT, TY_INT),
    B("رسوميات", "رسم_نقطة", "tbn_gfx_pixel", TY_VOID, TY_INT, TY_INT, TY_INT),
    B("رسوميات", "رسم_خط", "tbn_gfx_line", TY_VOID, TY_INT, TY_INT, TY_INT, TY_INT, TY_INT),
    B("رسوميات", "رسم_دائرة", "tbn_gfx_circle", TY_VOID, TY_INT, TY_INT, TY_INT, TY_INT),
    B("رسوميات", "رسم_مستطيل", "tbn_gfx_rect", TY_VOID, TY_INT, TY_INT, TY_INT, TY_INT, TY_INT),
    B("رسوميات", "حفظ_رسم", "tbn_gfx_save", TY_BOOL, TY_STRING),
    /* واجهات — واجهة طرفية تفاعلية */
    B("واجهات", "نافذة", "tbn_gui_window", TY_STRING, TY_STRING, TY_STRING),
    B("واجهات", "سؤال", "tbn_gui_prompt", TY_STRING, TY_STRING),
    B0("واجهات", "مفتاح", "tbn_gui_key", TY_STRING),
    { NULL, NULL, NULL, TY_UNKNOWN, { TY_UNKNOWN }, 0 }
};

size_t tibyan_builtin_total(void) {
    size_t n = 0;
    while (BUILTINS[n].name) n++;
    return n;
}
const Builtin *tibyan_builtin_index(size_t i) {
    return i < tibyan_builtin_total() ? &BUILTINS[i] : NULL;
}

const Builtin *tibyan_find_builtin(Program *prog, const char *name) {
    for (int i = 0; BUILTINS[i].name; i++) {
        if (!tibyan_name_eq(BUILTINS[i].name, name)) continue;
        if (!BUILTINS[i].lib) return &BUILTINS[i];
        for (size_t j = 0; j < prog->nlibs; j++)
            if (tibyan_name_eq(prog->libs[j], BUILTINS[i].lib)) return &BUILTINS[i];
        return NULL; /* known but library not imported */
    }
    return NULL;
}

const char *tibyan_builtin_lib_of(const char *name) {
    if (!name || !*name) return NULL;
    for (int i = 0; BUILTINS[i].name; i++)
        if (tibyan_name_eq(BUILTINS[i].name, name)) return BUILTINS[i].lib;
    return NULL;
}

/* عتبة الاقتراح: حركة أو حركتان في اسم من ٦ حروف فأكثر، وحركة واحدة في
   اسم أقصر. أوسع من ذلك يقترح اسمًا بعيدًا فيضلّل بدل أن ينفع. */
const char *tibyan_builtin_nearest(const char *name, const char **lib) {
    if (!name || !*name) return NULL;
    int len = tibyan_utf8_count(name);
    int maxd = len >= 6 ? 2 : 1;
    const char *best = NULL;
    int bestd = maxd + 1;
    const char *bestlib = NULL;
    for (int i = 0; BUILTINS[i].name; i++) {
        int d = tibyan_name_distance(BUILTINS[i].name, name);
        if (d == 0) continue; /* هو نفسه: لا اقتراح */
        if (d < bestd) { bestd = d; best = BUILTINS[i].name; bestlib = BUILTINS[i].lib; }
    }
    if (lib) *lib = bestlib;
    return best;
}
