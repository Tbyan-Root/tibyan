#!/bin/sh
# اختبارات تعرف_النص: قراءة نص عربي وإنجليزي من PNG وPGM، وأخطاء الملف واللغة.
# تحتاج libtesseract في النظام وملف اللغة tessdata/ara.traineddata، وإلا تُعلن التخطي.
set -u
TIBYAN="${1:-./tibyan}"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
PASS=0; FAIL=0
ok()  { PASS=$((PASS+1)); echo "ok - $1"; }
bad() { FAIL=$((FAIL+1)); echo "FAIL - $1"; }

PNG=tests/ocr/عينة-فاتورة.png
PGM=tests/ocr/عينة-فاتورة.pgm

# هل المحرك متاح أصلًا؟ نبني برنامجًا صغيرًا يستورد المكتبة
printf 'استورد "تعرف_النص"\nاطبع("جاهز")\n' > "$TMP/probe.tbn"
if ! "$TIBYAN" run "$TMP/probe.tbn" >"$TMP/out" 2>"$TMP/err"; then
    echo "ok - skipped (libtesseract غير مثبتة أو ملف اللغة ناقص)"
    echo "---"; echo "passed: $PASS, failed: $FAIL"
    exit 0
fi

# expect_has <الاسم> <المطلوب في الناتج> <مصدر>
expect_has() {
    name="$1"; want="$2"; src="$3"
    printf '%s\n' "$src" > "$TMP/t.tbn"
    out="$("$TIBYAN" run "$TMP/t.tbn" 2>"$TMP/err")"
    rc=$?
    if [ $rc -eq 0 ] && printf '%s' "$out" | grep -qF "$want"; then
        ok "$name"
    else
        bad "$name (rc=$rc)"; printf '%s\n' "$out" | head -5; cat "$TMP/err"
    fi
}

# expect_err <الاسم> <المطلوب في الخطأ> <مصدر>
expect_err() {
    name="$1"; want="$2"; src="$3"
    printf '%s\n' "$src" > "$TMP/t.tbn"
    out="$("$TIBYAN" run "$TMP/t.tbn" 2>"$TMP/err")"
    rc=$?
    if [ $rc -ne 0 ] && grep -qF "$want" "$TMP/err"; then
        ok "$name"
    else
        bad "$name (rc=$rc)"; cat "$TMP/err"; printf '%s\n' "$out"
    fi
}

expect_has "عربي من PNG" "فاتورة رقم 1234" "استورد \"تعرف_النص\"
اطبع(اقرأ_نص_صورة(\"$PNG\"))"

expect_has "عربي من PGM" "شركة النور" "استورد \"تعرف_النص\"
اطبع(اقرأ_نص_صورة(\"$PGM\"))"

expect_has "إنجليزي باختيار اللغة" "TOTAL 250 EGP" "استورد \"تعرف_النص\"
اطبع(اقرأ_نص_صورة_بلغ(\"$PNG\"، \"إنجليزي\"))"

expect_has "دقة صريحة" "فاتورة" "استورد \"تعرف_النص\"
اطبع(اقرأ_نص_صورة_بإعدادات(\"$PNG\"، \"عربي\"، ٣٠٠))"

expect_has "عدة صور" "شركة النور" "استورد \"تعرف_النص\"
اطبع(اقرأ_نصوص_صور([\"$PNG\"، \"$PGM\"]، \"عربي\"))"

expect_err "ملف غير موجود" "لا يوجد ملف صورة" "استورد \"تعرف_النص\"
اطبع(اقرأ_نص_صورة(\"$TMP/لا-يوجد.png\"))"

printf 'BM\x00\x00\x00\x00\x00\x00\x00\x00' > "$TMP/صورة.bmp"
expect_err "صيغة غير مدعومة" "غير مدعوم" "استورد \"تعرف_النص\"
اطبع(اقرأ_نص_صورة(\"$TMP/صورة.bmp\"))"

expect_err "ملف لغة غير موجود" "ملف اللغة" "استورد \"تعرف_النص\"
اطبع(اقرأ_نص_صورة_بلغ(\"$PNG\"، \"français\"))"

echo "---"
echo "passed: $PASS, failed: $FAIL"
[ "$FAIL" -eq 0 ]
