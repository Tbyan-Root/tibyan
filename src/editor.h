#ifndef TIBYAN_EDITOR_H
#define TIBYAN_EDITOR_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

int editor_run(const char *path, const char *self_exe);

/* Testable core */
size_t tibyan_utf8_decode(const char *s, size_t len, uint32_t *cp);
size_t tibyan_utf8_encode(uint32_t cp, char out[4]);
size_t tibyan_utf8_next(const char *s, size_t len, size_t pos);
size_t tibyan_utf8_prev(const char *s, size_t pos);
bool tibyan_cp_is_arabic(uint32_t cp);
uint32_t tibyan_arabic_shape(uint32_t cp, bool join_prev, bool join_next);
/* Shape a whole logical line; returns codepoint count written to out. */
size_t tibyan_shape_line(const uint32_t *cps, size_t n, uint32_t *out);
/* Visual order: order[visual_index] = logical index. Returns n. */
size_t tibyan_visual_order(const uint32_t *cps, size_t n, size_t *order);
/* Visual column (0..n) for a logical insertion point (0..n). */
size_t tibyan_logical_to_visual_col(const uint32_t *cps, size_t n, size_t logical_pos);
size_t tibyan_visual_col_to_logical(const uint32_t *cps, size_t n, size_t visual_col);
/* Bidi mirroring: bracket glyph shown in an RTL (odd-level) context */
uint32_t tibyan_mirror_cp(uint32_t cp);
/* فئات الاتجاه: الأرقام العربية المشرقية AN لا EN (قاعدة الأرقام) */
enum { TBN_BIDI_L = 0, TBN_BIDI_R = 1, TBN_BIDI_EN = 2, TBN_BIDI_AN = 3,
       TBN_BIDI_NEUTRAL = 4 };
int tibyan_bidi_class(uint32_t cp);
/* تحويل مفتاح رقم/نقطة عند الكتابة: 0-9 إلى ٠-٩ والنقطة بعد رقم
   إلى ٫، ما دام التحويل مفعّلًا (Ctrl+D يبدّله). يرجع نقطة الترميز. */
uint32_t tibyan_editor_convert_key(int key, bool enabled, bool prev_is_digit);

#endif
