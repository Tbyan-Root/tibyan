#!/bin/sh
# اختبارات طبقة الاتصال: بث SSE من العميل، ورفع multipart من العميل، ومقابس
# UDP، وحل أسماء DNS. كل شيء محلي على 127.0.0.1 وlocalhost، فلا شبكة خارجية.
set -u
TIBYAN="${1:-./tibyan}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

if [ ! -f "$ROOT/tests/connect_layer.tbn" ]; then
    echo "FAIL - missing tests/connect_layer.tbn"
    echo "---"
    echo "passed: 0, failed: 1"
    exit 1
fi

OUT="$("$TIBYAN" run "$ROOT/tests/connect_layer.tbn" 2>"$TMP/err")"
RC=$?

PASS=$(printf '%s\n' "$OUT" | grep -c '^ok - ')
FAIL=$(printf '%s\n' "$OUT" | grep -c '^FAIL - ')

printf '%s\n' "$OUT" | grep '^ok - \|^FAIL - ' || true

# فشل صامت: البرنامج مات أو لم يطبع شيئًا، فنقول ذلك صراحة
if [ "$PASS" -eq 0 ] && [ "$FAIL" -eq 0 ]; then
    FAIL=$((FAIL+1))
    echo "FAIL - the connection layer test program printed no checks (rc=$RC)"
fi
if [ "$RC" -ne 0 ] && [ "$FAIL" -eq 0 ]; then
    FAIL=$((FAIL+1))
    echo "FAIL - the connection layer test program exited with $RC"
fi
if [ -s "$TMP/err" ]; then
    sed -n '1,8p' "$TMP/err"
fi

echo "---"
echo "passed: $PASS, failed: $FAIL"
[ "$FAIL" -eq 0 ]
