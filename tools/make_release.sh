#!/bin/sh
# بناء حزمة إصدار تبيان: ثنائي لينكس + المصدر + الدليل والأمثلة، مع بصمات.
# الاستخدام: sh tools/make_release.sh <الإصدار>   (أو make release)
# الناتج: dist/tibyan-<الإصدار>-linux-x86_64.tar.gz و SHA256SUMS
set -eu
VERSION="${1:-$(cat VERSION)}"
NAME="tibyan-$VERSION-linux-x86_64"
DIST="dist"
STAGE="$DIST/$NAME"

command -v tar >/dev/null 2>&1 || { echo "خطأ: يحتاج tar" >&2; exit 1; }

rm -rf "$STAGE"
mkdir -p "$STAGE/man"

# الثنائي: يُبنى من المصدر إن لم يكن موجودًا
if [ ! -x ./tibyan ]; then
    echo "بناء tibyan..."
    make tibyan >/dev/null
fi
cp ./tibyan "$STAGE/tibyan"
chmod 0755 "$STAGE/tibyan"

# ما يحتاجه التثبيت والبناء من المصدر
for f in README.md LICENSE VERSION Makefile install.sh دليل-تبيان.md; do
    [ -e "$f" ] && cp -R "$f" "$STAGE/"
done
for d in src tools playground examples man دليل; do
    [ -d "$d" ] && cp -R "$d" "$STAGE/"
done
[ -f man/tibyan.1 ] && cp man/tibyan.1 "$STAGE/man/tibyan.1"

# لا نضخّم الحزمة بمخرجات بناء أو ملفات مؤقتة
rm -f "$STAGE"/src/*.o "$STAGE"/src/*.tibyan-tmp.c "$STAGE"/playground/playground 2>/dev/null || true
rm -rf "$STAGE"/.git

tar -czf "$DIST/$NAME.tar.gz" -C "$DIST" "$NAME"
( cd "$DIST" && sha256sum "$NAME.tar.gz" > SHA256SUMS )

echo "الحزمة: $DIST/$NAME.tar.gz"
echo "الحجم: $(du -h "$DIST/$NAME.tar.gz" | cut -f1)"
echo "البصمة: $(cat "$DIST/SHA256SUMS")"
