#!/bin/sh
# اختبار المشاريع الثلاثة: واجهة جيسون، مدونة، أرشيف مستندات.
# كل اختبار يشغّل خادمه في خيط ويستدعيه من تبيان نفسه، بلا إنترنت.
#
#   sh مشاريع/اختبار_المشاريع.sh [مسار-المترجم]
#
# يخرج بصفر لو نجحت الثلاثة، وبعدد المشاريع الفاشلة غير ذلك.
set -u

TIBYAN="${1:-./tibyan}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT" || exit 1

# ---- تجهيز البيئة ----
# بعض التوزيعات فيها المكتبة المشتركة بلا رابط تطوير (libtesseract.so)،
# فيفشل ربط برنامج يجمع SQLite وOCR. نصنع روابط في مجلد مؤقت ونضيفه للمسار.
LIBS=/tmp/tibyan-libs
mkdir -p "$LIBS"
for lib in tesseract sqlite3 ssl crypto; do
    if [ ! -e "/usr/lib/x86_64-linux-gnu/lib$lib.so" ]; then
        found=$(ls /usr/lib/x86_64-linux-gnu/lib"$lib".so.* 2>/dev/null | head -1)
        [ -n "$found" ] && ln -sf "$found" "$LIBS/lib$lib.so"
    fi
done
LIBRARY_PATH="$LIBS${LIBRARY_PATH:+:$LIBRARY_PATH}"
export LIBRARY_PATH

# ملفات لغة OCR: مجلد tessdata في المستودع، وإلا ما يضبطه المستخدم
if [ -z "${TESSDATA:-}" ] && [ -d "$ROOT/tessdata" ]; then
    TESSDATA="$ROOT/tessdata"
    export TESSDATA
fi

if [ ! -x "$TIBYAN" ]; then
    echo "المترجم غير موجود: $TIBYAN — ابنه أولًا بـ make"
    exit 1
fi

# ---- التشغيل ----
FAIL=0
for dir in واجهة-جيسون مدونة أرشيف-مستندات; do
    echo "== $dir"
    if "$TIBYAN" run "مشاريع/$dir/اختبار.tbn"; then
        echo "-- $dir: نجح"
    else
        echo "-- $dir: فشل"
        FAIL=$((FAIL + 1))
    fi
    echo
done

if [ "$FAIL" -eq 0 ]; then
    echo "النتيجة: المشاريع الثلاثة نجحت"
else
    echo "النتيجة: $FAIL مشروع فشل"
fi
[ "$FAIL" -eq 0 ]
