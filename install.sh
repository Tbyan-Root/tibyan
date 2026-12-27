#!/bin/sh
# تثبيت تبيان بسطر واحد:
#   curl -fsSL <رابط-هذا-الملف> | sh
# أو من داخل حزمة الإصدار بعد فكها:  sh install.sh
# متغيرات: TIBYAN_RELEASE_URL رابط حزمة .tar.gz، TIBYAN_PREFIX مجلد التثبيت
# (الافتراضي ~/.local)، TIBYAN_VERSION رقم الإصدار عند البناء من المصدر.
set -eu
PREFIX="${TIBYAN_PREFIX:-$HOME/.local}"
BIN_DIR="$PREFIX/bin"
MAN_DIR="$PREFIX/share/man/man1"

# جذر افتراضي = مجلد السكربت نفسه، فيعمل «sh مسار/install.sh» من أي مكان.
# في حالة «curl | sh» لا يوجد مسار سكربت حقيقي، فنرجع إلى المجلد الحالي.
SCRIPT_DIR=""
if [ -n "${0:-}" ] && [ -f "$0" ]; then
    SCRIPT_DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
fi
ROOT_DIR="${SCRIPT_DIR:-.}"

mkdir -p "$BIN_DIR" "$MAN_DIR"

install_tree() {
    # $1 = مجلد فيه tibyan وman/tibyan.1 (أو مصدر يُبنى)
    if [ -x "$1/tibyan" ]; then
        cp "$1/tibyan" "$BIN_DIR/tibyan"
    elif [ -f "$1/Makefile" ]; then
        echo "بناء تبيان من المصدر..."
        make -C "$1" tibyan >/dev/null
        cp "$1/tibyan" "$BIN_DIR/tibyan"
    else
        echo "خطأ: لا ثنائي ولا مصدر في $1" >&2
        exit 1
    fi
    chmod 0755 "$BIN_DIR/tibyan"
    if [ -f "$1/man/tibyan.1" ]; then
        cp "$1/man/tibyan.1" "$MAN_DIR/tibyan.1"
        chmod 0644 "$MAN_DIR/tibyan.1"
    fi
}

if [ -n "${TIBYAN_RELEASE_URL:-}" ]; then
    TMP="$(mktemp -d)"
    trap 'rm -rf "$TMP"' EXIT
    echo "تنزيل حزمة تبيان..."
    if command -v curl >/dev/null 2>&1; then
        curl -fsSL "$TIBYAN_RELEASE_URL" -o "$TMP/tibyan.tar.gz"
    elif command -v wget >/dev/null 2>&1; then
        wget -q "$TIBYAN_RELEASE_URL" -O "$TMP/tibyan.tar.gz"
    else
        echo "خطأ: يحتاج curl أو wget للتنزيل" >&2
        exit 1
    fi
    tar -xzf "$TMP/tibyan.tar.gz" -C "$TMP"
    # أول مجلد داخل الحزمة هو جذرها
    ROOT="$(find "$TMP" -mindepth 1 -maxdepth 1 -type d | head -n 1)"
    install_tree "${ROOT:-$TMP}"
elif [ -f "$ROOT_DIR/tibyan" ] || [ -f "$ROOT_DIR/Makefile" ]; then
    install_tree "$ROOT_DIR"
else
    echo "خطأ: حدّد TIBYAN_RELEASE_URL برابط حزمة الإصدار،" >&2
    echo "أو شغّل السكربت من داخل مجلد المصدر أو الحزمة المفكوكة:" >&2
    echo "  sh مسار/install.sh" >&2
    exit 1
fi

echo "ثُبّت تبيان: $("$BIN_DIR/tibyan" --version)"
case ":$PATH:" in
    *":$BIN_DIR:"*) ;;
    *) echo "تنبيه: أضف $BIN_DIR إلى PATH لاستدعاء tibyan من أي مكان." ;;
esac
