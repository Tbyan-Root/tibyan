#!/bin/sh
# اختبارات طبقة الويب: خادم حقيقي على 127.0.0.1 وعميل من اللغة نفسها.
# يغطي: رفع ملف multipart واستلام بايتاته كما هي، خدمة ملف ثابت ونوع محتواه،
# 404 و405، معامل مسار، دورة جلسة كاملة، وحماية الخروج من المجلد والملفات
# المخفية، ورفض التنسيق المشوّه، و413 للطلب الكبير.
# لا شبكة خارجية: كل الاتصالات إلى 127.0.0.1، والاختبار يمرّ على جهاز بلا إنترنت.
set -u
TIBYAN="${1:-./tibyan}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

if [ ! -f "$ROOT/tests/web_layer.tbn" ]; then
    echo "FAIL - missing tests/web_layer.tbn"
    echo "---"
    echo "passed: 0, failed: 1"
    exit 1
fi

OUT="$(TIBYAN_WEB_DIR="$TMP" TIBYAN_WEB_ROOT="$ROOT" "$TIBYAN" run "$ROOT/tests/web_layer.tbn" 2>"$TMP/err")"
RC=$?

PASS=$(printf '%s\n' "$OUT" | grep -c '^ok - ')
FAIL=$(printf '%s\n' "$OUT" | grep -c '^FAIL - ')

printf '%s\n' "$OUT" | grep '^ok - \|^FAIL - ' || true

# فشل صامت: البرنامج مات أو لم يطبع شيئًا، فنقول ذلك صراحة
if [ "$PASS" -eq 0 ] && [ "$FAIL" -eq 0 ]; then
    FAIL=$((FAIL+1))
    echo "FAIL - the web layer test program printed no checks (rc=$RC)"
fi
if [ "$RC" -ne 0 ] && [ "$FAIL" -eq 0 ]; then
    FAIL=$((FAIL+1))
    echo "FAIL - the web layer test program exited with $RC"
fi
if [ -s "$TMP/err" ]; then
    sed -n '1,5p' "$TMP/err"
fi

echo "---"
echo "passed: $PASS, failed: $FAIL"
[ "$FAIL" -eq 0 ]
