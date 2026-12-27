#!/bin/sh
# اختبار أمر «tibyan test» وإطار الاختبار المدمج (المكتبة القياسية «اختبار»).
# يتحقق من: الاكتشاف، التشغيل، كود الخروج، ورسالة الفشل (المجموعة والحالة
# والسطر والفعلي والمتوقع)، والملخص النهائي.
# التشغيل: sh tests/test_command_test.sh ./tibyan
set -u
TIBYAN="${1:-./tibyan}"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
PASS=0; FAIL=0

pass() { PASS=$((PASS+1)); echo "ok - $1"; }
fail() { FAIL=$((FAIL+1)); echo "FAIL - $1 $2"; }

# ---- اكتشاف ملفات المشروع وتشغيلها ----
if "$TIBYAN" test tests >"$TMP/out" 2>&1; then
    if grep -q "كل ملفات الاختبار نجحت" "$TMP/out" &&
       grep -q "شبكة.اختبار.tbn" "$TMP/out" &&
       grep -q "متعدد_الأجزاء.اختبار.tbn" "$TMP/out" &&
       grep -q "تقرير الاختبار" "$TMP/out"; then
        pass "test runs repo test files and reports green"
    else
        fail "test runs repo test files" "(output incomplete)"
        sed -n '1,20p' "$TMP/out"
    fi
else
    fail "test runs repo test files" "(exit code not 0)"
    sed -n '1,20p' "$TMP/out"
fi

# الملخص يجمع عدد الملفات
if grep -q "الملفات: ٢" "$TMP/out"; then
    pass "test summary counts both files"
else
    fail "test summary counts both files" "$(grep -m1 'الملفات' "$TMP/out")"
fi

# ---- --list يعرض ما سيشغّله دون تشغيل ----
if "$TIBYAN" test tests --list >"$TMP/list" 2>&1 &&
   [ "$(grep -c 'اختبار.tbn' "$TMP/list")" -ge 2 ] &&
   ! grep -q "تقرير الاختبار" "$TMP/list"; then
    pass "test --list prints files without running"
else
    fail "test --list" "$(cat "$TMP/list")"
fi

# ---- ملف فاشل: كود الخروج، واسم المجموعة والحالة، والسطر، والفعلي والمتوقع ----
mkdir -p "$TMP/فاشل"
cat > "$TMP/فاشل/حساب.اختبار.tbn" <<'EOF'
استورد "اختبار"

وصف("حساب")
اختبار("الجمع")
توقّع_يساوي(٢ + ٢، ٥)
تقرير()
EOF
if "$TIBYAN" test "$TMP/فاشل" >"$TMP/fail.out" 2>&1; then
    fail "failing test exits 1" "(exit code was 0)"
else
    if grep -q "حساب › الجمع" "$TMP/fail.out" &&
       grep -q "في السطر ٥" "$TMP/fail.out" &&
       grep -q "الفعلي ٤" "$TMP/fail.out" &&
       grep -q "المتوقع ٥" "$TMP/fail.out" &&
       grep -q "ملفات فاشلة" "$TMP/fail.out"; then
        pass "failing test exits 1 with group, case, line, actual, expected"
    else
        fail "failing test message" "$(cat "$TMP/fail.out")"
    fi
fi

# ---- فرق النوع يُشرح في الرسالة ----
mkdir -p "$TMP/نوع"
cat > "$TMP/نوع/نوع.اختبار.tbn" <<'EOF'
استورد "اختبار"

وصف("نوع")
اختبار("نص مقابل رقم")
توقّع_يساوي("٤٢"، ٤٢)
تقرير()
EOF
"$TIBYAN" test "$TMP/نوع" >"$TMP/type.out" 2>&1
if grep -q "النوعان مختلفان: نص وصحيح" "$TMP/type.out"; then
    pass "type mismatch is explained in the failure message"
else
    fail "type mismatch message" "$(cat "$TMP/type.out")"
fi

# ---- حدود توقّع_قريب: التسامح نفسه ينجح، وما فوقه يفشل ----
mkdir -p "$TMP/قريب"
cat > "$TMP/قريب/قريب.اختبار.tbn" <<'EOF'
استورد "اختبار"

وصف("قريب")
اختبار("على حد التسامح بالضبط")
توقّع_قريب(١٫٥، ١٫٠، ٠٫٥)

اختبار("فوق التسامح بقليل")
توقّع_قريب(١٫٦، ١٫٠، ٠٫٥)

اختبار("تسامح سالب مرفوض")
توقّع_قريب(١٫٠، ١٫٠، -٠٫١)
تقرير()
EOF
"$TIBYAN" test "$TMP/قريب" >"$TMP/near.out" 2>&1
if grep -q "الحالات: ٣ (ناجحة ١، فاشلة ٢)" "$TMP/near.out" &&
   grep -q "التسامح سالب" "$TMP/near.out"; then
    pass "near expects tolerance boundary exactly"
else
    fail "near tolerance boundary" "$(cat "$TMP/near.out")"
fi

# ---- توقّع_يرفع_خطأ: يُنادى داخل التقط، والفشل لو لم يُرفع خطأ ----
mkdir -p "$TMP/خطأ"
cat > "$TMP/خطأ/رفع.اختبار.tbn" <<'EOF'
استورد "اختبار"

وصف("أخطاء")
اختبار("القسمة على صفر ترفع خطأً")
حاول:
    متغير س = ١ / ٠
    فشل("كان يجب أن يرفع خطأً")
التقط (رسالة):
    توقّع_يرفع_خطأ(رسالة)
    توقّع_يحتوي(رسالة، "قسمة على صفر")

اختبار("العملية السليمة لا ترفع خطأً")
توقّع_يساوي(١ + ١، ٢)
تقرير()
EOF
if "$TIBYAN" test "$TMP/خطأ" >"$TMP/raise.out" 2>&1; then
    if grep -q "الحالات: ٢ (ناجحة ٢، فاشلة ٠)" "$TMP/raise.out"; then
        pass "expect_raises works inside try/catch"
    else
        fail "expect_raises counts" "$(cat "$TMP/raise.out")"
    fi
else
    fail "expect_raises works inside try/catch" "(exit code not 0)"
    cat "$TMP/raise.out"
fi

# ---- توقّع بلا اختبار قبله يُحسب في حالة ضمنية ----
mkdir -p "$TMP/ضمني"
cat > "$TMP/ضمني/ضمني.اختبار.tbn" <<'EOF'
استورد "اختبار"

وصف("بلا اختبار")
توقّع_يساوي(١، ١)
تقرير()
EOF
if "$TIBYAN" test "$TMP/ضمني" >"$TMP/implicit.out" 2>&1 &&
   grep -q "الحالات: ١ (ناجحة ١، فاشلة ٠)" "$TMP/implicit.out"; then
    pass "expectation without a case is counted in an implicit case"
else
    fail "implicit case" "$(cat "$TMP/implicit.out")"
fi

# ---- مجلد بلا ملفات اختبار: خطأ واضح وكود ١ ----
mkdir -p "$TMP/فراغ"
if "$TIBYAN" test "$TMP/فراغ" >"$TMP/empty.out" 2>&1; then
    fail "empty dir is an error" "(exit code was 0)"
else
    if grep -q "لم أجد ملفات اختبار" "$TMP/empty.out"; then
        pass "empty dir gives a clear message and exit 1"
    else
        fail "empty dir message" "$(cat "$TMP/empty.out")"
    fi
fi

# ---- ملف اختبار لا يُترجم: يُحسب فاشلًا لا ينهار ----
mkdir -p "$TMP/مكسور"
printf 'استورد "اختبار"\nاطبع(غير_معرّف)\n' > "$TMP/مكسور/مكسور.اختبار.tbn"
if "$TIBYAN" test "$TMP/مكسور" >"$TMP/broken.out" 2>&1; then
    fail "broken test file fails" "(exit code was 0)"
else
    if grep -q "فاشلة ١" "$TMP/broken.out"; then
        pass "broken test file counts as a failure"
    else
        fail "broken test file" "$(cat "$TMP/broken.out")"
    fi
fi

# ---- ملف واحد بالمسار المباشر يعمل مثل المجلد ----
if "$TIBYAN" test tests/شبكة.اختبار.tbn >"$TMP/one.out" 2>&1 &&
   grep -q "الملفات: ١" "$TMP/one.out"; then
    pass "test accepts a single test file"
else
    fail "test single file" "$(cat "$TMP/one.out")"
fi

echo "---"
echo "passed: $PASS, failed: $FAIL"
[ "$FAIL" -eq 0 ]
