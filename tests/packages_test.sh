#!/bin/sh
# اختبارات نظام الحزم والاستيراد: المسار النسبي، حزمة مكتبات/،
# الماسة (استيراد نفس الوحدة مرتين)، الوحدة المفقودة، والاستيراد الدائري.
# الاستخدام: sh tests/packages_test.sh [مسار-تبيان]
case "${1:-./tibyan}" in
    /*) TIBYAN="${1:-./tibyan}" ;;
    *)  TIBYAN="$(cd "$(dirname "${1:-./tibyan}")" && pwd)/$(basename "${1:-./tibyan}")" ;;
esac
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
PASS=0; FAIL=0

ok()   { PASS=$((PASS+1)); echo "ok - $1"; }
bad()  { FAIL=$((FAIL+1)); echo "FAIL - $1"; }

# ---- مشروع تجريبي بحزمة مكتبات ----
mkdir -p "$TMP/مكتبات/حسابيات" "$TMP/مكتبات/أ" "$TMP/مكتبات/ب"
: > "$TMP/تبيان.حزمة"
cat > "$TMP/مكتبات/حسابيات/حسابيات.tbn" <<'EOF'
اطبع "تحميل حسابيات"
دالة ضعف(ن: صحيح) صحيح:
    أرجع ن * ٢
EOF
cat > "$TMP/مكتبات/أ/أ.tbn" <<'EOF'
استورد "حسابيات"
دالة أ() صحيح:
    أرجع ضعف(١)
EOF
cat > "$TMP/مكتبات/ب/ب.tbn" <<'EOF'
استورد "حسابيات"
دالة ب() صحيح:
    أرجع ضعف(٢)
EOF
cat > "$TMP/main.tbn" <<'EOF'
استورد "أ"
استورد "ب"
اطبع(أ() + ب())
EOF

# ---- ١+٢: حزمة مكتبات/ والماسة ----
out="$(cd "$TMP" && "$TIBYAN" run main.tbn 2>"$TMP/err")"
rc=$?
loads="$(printf '%s\n' "$out" | grep -c 'تحميل حسابيات')"
if [ $rc -eq 0 ] && [ "$(printf '%s\n' "$out" | tail -1)" = "٦" ]; then
    ok "package import and call"
else bad "package import and call [$out]"; cat "$TMP/err"; fi
if [ "$loads" = "1" ]; then
    ok "diamond imports load module once"
else bad "diamond imports load module once (loaded $loads times)"; fi

# ---- ٣: استيراد نسبي لملف مجاور ----
cat > "$TMP/جوار.tbn" <<'EOF'
دالة ثلاثة() صحيح:
    أرجع ٣
EOF
cat > "$TMP/rel.tbn" <<'EOF'
استورد "جوار"
اطبع(ثلاثة())
EOF
out="$(cd "$TMP" && "$TIBYAN" run rel.tbn 2>"$TMP/err")"
if [ "$out" = "٣" ]; then ok "relative import"; else bad "relative import [$out]"; cat "$TMP/err"; fi

# ---- ٤: وحدة مفقودة ----
printf 'استورد "لا_يوجد"\n' > "$TMP/miss.tbn"
if (cd "$TMP" && "$TIBYAN" check miss.tbn) 2>"$TMP/err"; then
    bad "missing module should error"
elif grep -q "لا يمكن فتح الملف" "$TMP/err" && grep -q "الإصلاح:" "$TMP/err"; then
    ok "missing module reports file and fix"
else bad "missing module reports file and fix"; cat "$TMP/err"; fi

# ---- ٥: استيراد دائري ----
cat > "$TMP/مكتبات/أ/أ.tbn" <<'EOF'
استورد "ب"
EOF
cat > "$TMP/مكتبات/ب/ب.tbn" <<'EOF'
استورد "أ"
EOF
if (cd "$TMP" && "$TIBYAN" check main.tbn) 2>"$TMP/err"; then
    bad "circular import should error"
elif grep -q "استيراد دائري" "$TMP/err" && grep -q "اكسر الدائرة" "$TMP/err"; then
    ok "circular import reports cycle and fix"
else bad "circular import reports cycle and fix"; cat "$TMP/err"; fi

echo "---"
echo "passed: $PASS, failed: $FAIL"
[ "$FAIL" -eq 0 ]
