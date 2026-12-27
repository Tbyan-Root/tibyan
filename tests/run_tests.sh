#!/bin/sh
# Tibyan compiler test suite
set -u
TIBYAN="${1:-./tibyan}"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
PASS=0; FAIL=0

# ترحيل تلقائي لأي مصدر بالصيغة القديمة قبل التشغيل
migrate() { for f in "$@"; do "$TIBYAN" fmt --from-braces "$f" >/dev/null 2>&1 || true; done; }

# expect_ok <name> <expected-output> <source>
expect_ok() {
    name="$1"; expected="$2"; src="$3"
    printf '%s\n' "$src" > "$TMP/t.tbn"
    # ترحيل تلقائي: حوّل أي مصدر بالصيغة القديمة إلى الصيغة الحالية قبل التشغيل
    "$TIBYAN" fmt --from-braces "$TMP/t.tbn" >/dev/null 2>&1 || true
    out="$("$TIBYAN" run "$TMP/t.tbn" 2>"$TMP/err")"
    rc=$?
    if [ $rc -eq 0 ] && [ "$out" = "$expected" ]; then
        PASS=$((PASS+1)); echo "ok - $name"
    else
        FAIL=$((FAIL+1)); echo "FAIL - $name (rc=$rc out=[$out] expected=[$expected])"; cat "$TMP/err"
    fi
}
# expect_err <name> <source> [stderr-pattern]
expect_err() {
    name="$1"; src="$2"; pat="${3:-خطأ}"
    printf '%s\n' "$src" > "$TMP/t.tbn"
    # ترحيل تلقائي: حوّل أي مصدر بالصيغة القديمة إلى الصيغة الحالية قبل التشغيل
    "$TIBYAN" fmt --from-braces "$TMP/t.tbn" >/dev/null 2>&1 || true
    out="$("$TIBYAN" run "$TMP/t.tbn" 2>"$TMP/err")"
    rc=$?
    if [ $rc -ne 0 ] && grep -q "$pat" "$TMP/err"; then
        PASS=$((PASS+1)); echo "ok - $name"
    else
        FAIL=$((FAIL+1)); echo "FAIL - $name (rc=$rc out=[$out])"; cat "$TMP/err"
    fi
}

expect_ok "precedence" "١٤" 'اطبع(2 + 3 * 4)'
expect_ok "parentheses" "٢٠" 'اطبع((2 + 3) * 4)'
expect_ok "power right-assoc" "٥١٢" 'اطبع(2 ^ 3 ^ 2)'
expect_ok "subtraction left-assoc" "٣" 'اطبع(10 - 4 - 3)'
expect_ok "int widening" "٣٫٥" 'متغير س: عشري = 3
اطبع(س + 0.5)'
expect_ok "comparison logic" "صح" 'اطبع(1 < 2 && 3 >= 3 || خطأ)'
expect_ok "if else" "كبير" 'لو (5 > 3) { اطبع("كبير") } وإلا { اطبع("صغير") }'
expect_ok "while loop" "١٥" 'متغير م: صحيح = 0
متغير ع: صحيح = 1
طالما (ع <= 5) { م = م + ع
ع = ع + 1 }
اطبع(م)'
expect_ok "function" "٤٢" 'دالة جمع(أ: صحيح، ب: صحيح) -> صحيح { أرجع أ + ب }
اطبع(جمع(20, 22))'
expect_ok "arabic comma" "٧" 'دالة جمع(أ: صحيح، ب: صحيح) -> صحيح { أرجع أ + ب }
اطبع(جمع(3، 4))'
expect_ok "empty file" "" ''
expect_ok "bool print" "خطأ" 'اطبع(1 == 2)'

expect_err "division by zero int" 'اطبع(1 / 0)' "قسمة على صفر"
expect_err "division by zero double" 'اطبع(1.0 / 0.0)' "قسمة على صفر"
expect_err "nan rejection" 'اطبع((-1.0) ^ 0.5)' "غير منتهية"
expect_err "infinity rejection" 'اطبع(1e308 * 1e308)' "غير منتهية"
expect_err "type mismatch" 'متغير س: صحيح = 1.5' "لا يناسب"
expect_err "type mismatch bool" 'متغير س: منطقي = 1' "لا يناسب"
expect_err "undefined variable" 'اطبع(غير_موجود)' "غير معرّف"
expect_err "undefined function" 'اطبع(مجهولة(1))' "غير معرّفة"
expect_err "wrong arg count" 'دالة ف(أ: صحيح) -> صحيح { أرجع أ }
اطبع(ف(1, 2))' "تتوقع"
expect_err "unbalanced parens" 'اطبع((1 + 2)' "قوس"
expect_err "condition not bool" 'لو (1) { اطبع(1) }' "منطقيًا"
# تعريف ضمني مثل بايثون: الإسناد البسيط لأول مرة يعرّف المتغير بنوع مستنتج.
expect_ok "implicit definition" "٥" 'س = 5
اطبع(س)'
expect_err "compound assign undefined" 'س += 5' "غير معرّف"

# deeply nested expression (parse depth cap)
python3 -c "print('اطبع(' + '('*300 + '1' + ')'*300 + ')')" > "$TMP/deep.tbn"
if "$TIBYAN" run "$TMP/deep.tbn" 2>"$TMP/err"; then
    FAIL=$((FAIL+1)); echo "FAIL - deep nesting should error"
else
    if grep -q "متداخل" "$TMP/err"; then PASS=$((PASS+1)); echo "ok - deep nesting cap";
    else FAIL=$((FAIL+1)); echo "FAIL - deep nesting wrong error"; cat "$TMP/err"; fi
fi

# multi-file import
mkdir -p "$TMP/proj"
printf 'دالة ضعف(س: صحيح) -> صحيح { أرجع س * 2 }\n' > "$TMP/proj/helper.tbn"
printf 'استورد "helper"\nاطبع(ضعف(21))\n' > "$TMP/proj/main.tbn"
migrate "$TMP/proj/helper.tbn" "$TMP/proj/main.tbn"
out="$("$TIBYAN" run "$TMP/proj/main.tbn" 2>"$TMP/err")"
if [ "$out" = "٤٢" ]; then PASS=$((PASS+1)); echo "ok - multi-file import";
else FAIL=$((FAIL+1)); echo "FAIL - multi-file import [$out]"; cat "$TMP/err"; fi

# circular import
printf 'استورد "b"\nدالة أ() -> صحيح { أرجع 1 }\n' > "$TMP/proj/a.tbn"
printf 'استورد "a"\nدالة ب() -> صحيح { أرجع 2 }\n' > "$TMP/proj/b.tbn"
if "$TIBYAN" run "$TMP/proj/a.tbn" 2>"$TMP/err"; then
    FAIL=$((FAIL+1)); echo "FAIL - circular import should error"
else
    if grep -q "دائري" "$TMP/err"; then PASS=$((PASS+1)); echo "ok - circular import";
    else FAIL=$((FAIL+1)); echo "FAIL - circular import wrong error"; cat "$TMP/err"; fi
fi

# build produces a native binary that runs standalone
printf 'اطبع(6 * 7)\n' > "$TMP/b.tbn"
if "$TIBYAN" build "$TMP/b.tbn" -o "$TMP/b" && [ "$("$TMP/b")" = "٤٢" ]; then
    PASS=$((PASS+1)); echo "ok - build native binary"
else
    FAIL=$((FAIL+1)); echo "FAIL - build native binary"
fi

# generated C is warning-free under -Wall -Wextra -Werror
if "$TIBYAN" build examples/main.tbn -o "$TMP/ex" --emit-c "$TMP/ex.c" \
   && cc -std=c11 -Wall -Wextra -Werror -O2 -o "$TMP/ex2" "$TMP/ex.c" -lm; then
    PASS=$((PASS+1)); echo "ok - generated C warning-free"
else
    FAIL=$((FAIL+1)); echo "FAIL - generated C warning-free"
fi

# ---- أساسيات اللغة ----
expect_ok "comments" "١" '# تعليق
// آخر
/* متعدد
الأسطر */
اطبع(1)'
expect_ok "const and inference" "٣٫١٤" 'ثابت ط = 3.14
اطبع(ط)'
expect_err "const assign" 'ثابت س = 1
س = 2' "ثابت"
expect_ok "arabic digits" "٤٢" 'اطبع(٤٢)'
expect_ok "hex binary" "٢١" 'اطبع(0x10 + 0b101)'
expect_ok "modulo bitwise" "٢ ٢ ٧ ١٦" 'اطبع(17 % 5, 6 & 3, 6 | 3, 1 << 4)'
expect_ok "compound assign" "١٦" 'متغير س = 5
س += 3
س *= 2
اطبع(س)'
expect_ok "break continue" "١٢٤٥" 'متغير ع = 0
طالما (ع < 10) { ع++ لو (ع == 3) { استمر } لو (ع == 6) { كسر } اكتب(ع) }
اطبع("")'
expect_ok "foreach step" "٠٣٦٩" 'لكل i في 0..10 خطوة 3 { اكتب(i) }
اطبع("")'
expect_ok "do while" "مرة" 'افعل { اطبع("مرة") } طالما (خطأ)'
expect_ok "switch int" "جيد" 'اختر (8) { حالة 9: اطبع("ممتاز") حالة 8: اطبع("جيد") افتراضي: اطبع("أخرى") }'
expect_ok "switch string" "٢" 'اختر ("ب") { حالة "أ": اطبع(1) حالة "ب": اطبع(2) افتراضي: اطبع(3) }'
expect_ok "ternary" "ناجح" 'اطبع(85 >= 50 ? "ناجح" : "راسب")'
expect_ok "struct" "نقطة{س: ١٠, ص: ٤, اسم: أ}
١٤" 'بنية نقطة { س: صحيح، ص: صحيح، اسم: نص }
دالة مجموع(ن: نقطة) -> صحيح { أرجع ن.س + ن.ص }
متغير ن = نقطة(3, 4, "أ")
ن.س = 10
اطبع(ن)
اطبع(مجموع(ن))'
expect_ok "json parse and build" "أحمد
٢٠
٣" 'استورد "بيانات"
متغير ك = جيسون_تحليل("{\"الاسم\":\"أحمد\",\"العمر\":20,\"ق\":[1,2,3]}")
اعرض جيسون_مفتاح(ك، "الاسم")
اعرض جيسون_مفتاح(ك، "العمر")
اعرض جيسون_طول(جيسون_مفتاح(ك، "ق"))'
expect_ok "json invalid is rejected" "خطأ" 'استورد "بيانات"
لو جيسون_سليم("{\"أ\":1,}"):
    اعرض "صح"
وإلا:
    اعرض "خطأ"'
expect_ok "utf8 byte length" "٢
١" 'استورد "نصوص"
اعرض طول_بايتات("أ")
اعرض طول_بايتات("a")'
expect_ok "storage documents and table" "صح
٢٠
٢
١" 'استورد "تخزين"
استورد "بيانات"
متغير مج = "/tmp/tbn-store-test"
حذف_ملف(مج + "/جدول.jsonl")
اعرض احفظ_مستند(مج، "س"، {"العمر": 20})
اعرض جيسون_مفتاح(اقرأ_مستند(مج، "س")، "العمر")
جدول_أضف(مج، {"الاسم": "أ"})
جدول_أضف(مج، {"الاسم": "ب"})
اعرض جدول_عدد(مج)
اعرض طول_قائمة(جدول_ابحث(مج، "الاسم"، "ب"))'
expect_ok "http server answers a request" "HTTP/1.1 200 OK" 'استورد "خادم"
متغير خ = ابدأ(٠)
متغير عميل = اتصل_بمنفذ("127.0.0.1"، المنفذ(خ))
أرسل_نص(عميل، "GET / HTTP/1.1")
أرسل_نص(عميل، "")
متغير اتصال = اقبل(خ)
متغير ط = اقرأ_طلب(اتصال)
رد_نص(اتصال، "أهلًا")
اعرض استقبل_نص(عميل)
أغلق(اتصال)
أغلق_مقبس(عميل)
أغلق_مقبس(خ)'
expect_ok "string interpolation and escaped braces" "الطالبة سارة عمرها ٢٢ سنة
مفتاح {س} حرفي" 'متغير الاسم: نص = "سارة"
متغير العمر: صحيح = ٢٢
اطبع("الطالبة {الاسم} عمرها {العمر} سنة")
اطبع("مفتاح {{س}} حرفي")'
expect_ok "graphics writes a real png" "صح
صح" 'استورد "رسوميات"
استورد "ملفات"
استورد "نصوص"
حذف_ملف("/tmp/tbn-gfx.png")
رسم_جديد(٨، ٨)
رسم_مستطيل(٠، ٠، ٤، ٤، 0xFF0000)
اطبع(حفظ_رسم("/tmp/tbn-gfx.png"))
اطبع(طول_بايتات(قراءة_ملف("/tmp/tbn-gfx.png")) > ٥٠)'
expect_ok "list remove by value" "صح
٢" 'استورد "مجموعات"
متغير ق: قائمة = ["أ"، "ب"، "ج"]
اطبع(احذف_من_قائمة(ق، "ب"))
اطبع(طول_قائمة(ق))'
expect_ok "poll reports a ready socket" "١" 'استورد "شبكة"
استورد "مجموعات"
متغير خ: صحيح = افتح_منفذ(٠)
متغير عميل: صحيح = اتصل_بمنفذ("127.0.0.1"، منفذ_المقبس(خ))
اطبع(طول_قائمة(انتظر_جاهز([خ]، ٢٠٠٠)))
أغلق_مقبس(عميل)
أغلق_مقبس(خ)'
expect_ok "threads talk through a channel" "من عامل" 'استورد "خيوط"
ثابت القناة: صحيح = قناة()
دالة عامل():
    أرسل_لقناة(القناة، "من عامل")
متغير خ: صحيح = شغّل_خيط("عامل")
اطبع(استقبل_من_قناة(القناة))
انتظر_خيط(خ)
أغلق_قناة(القناة)'
expect_ok "thread count is sane" "صح" 'استورد "خيوط"
اطبع(عدد_الأنوية() > ٠)'
# قاعدة تحتاج مكتبة SQLite في النظام؛ نتخطى اختبارها لو غير متاحة
printf 'int main(void){return 0;}\n' > "$TMP/sq.c"
if cc "$TMP/sq.c" -l:libsqlite3.so.0 -o "$TMP/sq" 2>/dev/null; then HAVE_SQLITE=1; else HAVE_SQLITE=0; fi
if [ "$HAVE_SQLITE" = 1 ]; then
expect_ok "sqlite rows as maps" "سارة ٢٢
محمد ٢٦" 'استورد "قاعدة"
استورد "ملفات"
استورد "مجموعات"
حذف_ملف("/tmp/tbn-test.db")
متغير ق: صحيح = افتح_قاعدة("/tmp/tbn-test.db")
أنشئ_جدول(ق، "طلاب"، {"الاسم": "نص"، "العمر": "صحيح"})
أضف_صف(ق، "طلاب"، {"الاسم": "محمد"، "العمر": ٢٦})
أضف_صف(ق، "طلاب"، {"الاسم": "سارة"، "العمر": ٢٢})
لكل ص في استعلم(ق، "SELECT الاسم, العمر FROM طلاب ORDER BY العمر"):
    اطبع(قيمة_قاموس(ص، "الاسم") + " " + تحويل_نص(قيمة_قاموس(ص، "العمر")))
أغلق_قاعدة(ق)'
expect_ok "sqlite binds values and counts" "١" 'استورد "قاعدة"
استورد "ملفات"
استورد "مجموعات"
حذف_ملف("/tmp/tbn-test2.db")
متغير ق: صحيح = افتح_قاعدة("/tmp/tbn-test2.db")
أنشئ_جدول(ق، "مهام"، {"العنوان": "نص"})
أضف_صف(ق، "مهام"، {"العنوان": "أشتري لبن"})
أضف_صف(ق، "مهام"، {"العنوان": "أذاكر تبيان"})
متغير نتيجة: قائمة = استعلم_بقيم(ق، "SELECT العنوان FROM مهام WHERE العنوان = ?"، ["أذاكر تبيان"])
اطبع(طول_قائمة(نتيجة))
أغلق_قاعدة(ق)'
fi
# ---- مكتبتان بأعلام ربط C معًا (قاعدة + تعرف_النص) ----
# العلّة: محاولة ربط مكتبة كانت تكتب مكان علم مكتبة أخرى، فيفشل البناء
# وتنسب الرسالة الفشل لمكتبة ليست السبب. الفحص هنا لا يعتمد على وجود
# المكتبتين: نلتفّ حول المترجم بسكربت يسجّل الأعلام التي وصلته، فنرى تركيب
# سطر الربط دائمًا، ونحاكي غياب كل مكتبة على حدة.
REAL_CC="$(command -v cc || command -v gcc || command -v clang || true)"
if [ -n "$REAL_CC" ]; then

cat > "$TMP/both.tbn" <<'TBN'
استورد "قاعدة"
استورد "تعرف_النص"
اطبع("جاهز")
TBN

# probe_lib <مصدر C> <أعلام> — هل تربط المكتبة على هذا الجهاز؟
probe_lib() {
    printf '%s\n' "$1" > "$TMP/probe.c"
    shift
    "$REAL_CC" "$TMP/probe.c" "$@" -o "$TMP/probe.bin" >/dev/null 2>&1
}
have_sqlite=0
for f in "-l:libsqlite3.so.0" "-lsqlite3"; do
    if probe_lib 'extern int sqlite3_libversion_number(void); int main(void){return sqlite3_libversion_number()>0?0:1;}' "$f"; then
        have_sqlite=1; break
    fi
done
have_tess=0
for f in "-ltesseract" "-l:libtesseract.so.5" "-l:libtesseract.so.4"; do
    if probe_lib 'extern void *TessBaseAPICreate(void); int main(void){return TessBaseAPICreate()!=0?0:1;}' "$f"; then
        have_tess=1; break
    fi
done

# سكربت مترجم يسجّل كل سطر ربط وصل إليه، ثم يمرّره إلى المترجم الحقيقي
LOG="$TMP/cc-args.log"
cat > "$TMP/cc-log.sh" <<EOF
#!/bin/sh
printf '%s\n' "\$*" >> "$LOG"
exec "$REAL_CC" "\$@"
EOF
chmod +x "$TMP/cc-log.sh"
: > "$LOG"
TIBYAN_CC="$TMP/cc-log.sh" "$TIBYAN" build "$TMP/both.tbn" -o "$TMP/both" \
    >"$TMP/both.out" 2>"$TMP/both.err"
both_rc=$?

# آخر سطر ربط للبرنامج نفسه (برامج التحقق لها ملفات أخرى)
link_line="$(grep -F "$TMP/both.tibyan-tmp.c" "$LOG" | tail -1)"
# بعد_source <نمط> — العلم موجود مرة واحدة وبعد وحدة البرنامج، لا قبلها
flag_after_src() {
    printf '%s\n' "$link_line" | awk -v pat="$1" -v src="both.tibyan-tmp.c" '
        { after = 0; seen_after = 0; seen_before = 0; count = 0 }
        {
            for (i = 1; i <= NF; i++) {
                if (index($i, src)) { after = 1; continue }
                if (index($i, pat)) {
                    count++
                    if (after) seen_after = 1; else seen_before = 1
                }
            }
        }
        END { exit (count == 1 && seen_after && !seen_before) ? 0 : 1 }'
}
if [ -n "$link_line" ] && flag_after_src "sqlite"; then
    PASS=$((PASS+1)); echo "ok - two libs: sqlite link flag once, after the program unit"
else
    FAIL=$((FAIL+1)); echo "FAIL - two libs: sqlite link flag once, after the program unit"; echo "  [$link_line]"
fi
if [ -n "$link_line" ] && flag_after_src "tesseract"; then
    PASS=$((PASS+1)); echo "ok - two libs: tesseract link flag once, after the program unit"
else
    FAIL=$((FAIL+1)); echo "FAIL - two libs: tesseract link flag once, after the program unit"; echo "  [$link_line]"
fi
# لا علم مكرر في سطر الربط (تكرار يعني تجميعًا خاطئًا للأعلام)
dup_flags="$(printf '%s\n' "$link_line" | tr ' ' '\n' | sort | uniq -d | tr '\n' ' ')"
if [ -n "$link_line" ] && [ -z "$dup_flags" ]; then
    PASS=$((PASS+1)); echo "ok - two libs: no duplicate link flag"
else
    FAIL=$((FAIL+1)); echo "FAIL - two libs: no duplicate link flag [$dup_flags]"
fi

# البناء ينجح لو المكتبتان موجودتان، وإلا فالرسالة تسمّي الناقصة وحدها
if [ "$have_sqlite" = 1 ] && [ "$have_tess" = 1 ]; then
    if [ $both_rc -eq 0 ] && [ "$("$TMP/both" 2>/dev/null)" = "جاهز" ]; then
        PASS=$((PASS+1)); echo "ok - two libs: build and run"
    else
        FAIL=$((FAIL+1)); echo "FAIL - two libs: build and run (rc=$both_rc)"; cat "$TMP/both.err"
    fi
else
    named=1
    if [ "$have_sqlite" = 0 ]; then grep -q 'sqlite3' "$TMP/both.err" || named=0
    else grep -q 'sqlite3' "$TMP/both.err" && named=0; fi
    if [ "$have_tess" = 0 ]; then grep -q 'tesseract' "$TMP/both.err" || named=0
    else grep -q 'tesseract' "$TMP/both.err" && named=0; fi
    if [ $both_rc -ne 0 ] && [ "$named" = 1 ]; then
        PASS=$((PASS+1)); echo "ok - two libs: missing library is the one named"
    else
        FAIL=$((FAIL+1)); echo "FAIL - two libs: missing library is the one named (rc=$both_rc)"; cat "$TMP/both.err"
    fi
fi

# محاكاة غياب tesseract: المترجم يرفض علمها وحده، فتبقى sqlite سليمة.
# هذا هو انحدار العلّة الأصلية: كانت الرسالة تتّهم tesseract دائمًا.
cat > "$TMP/cc-no-tess.sh" <<EOF
#!/bin/sh
case " \$* " in
  *"-ltesseract "*|*"libtesseract.so"*) echo "cannot find -ltesseract" >&2; exit 1;;
esac
exec "$REAL_CC" "\$@"
EOF
chmod +x "$TMP/cc-no-tess.sh"
TIBYAN_CC="$TMP/cc-no-tess.sh" "$TIBYAN" build "$TMP/both.tbn" -o "$TMP/both-t" 2>"$TMP/be-t"
tess_rc=$?
want_sqlite=0; [ "$have_sqlite" = 0 ] && want_sqlite=1
named=1
[ $tess_rc -ne 0 ] || named=0
grep -q 'tesseract' "$TMP/be-t" || named=0
if [ "$want_sqlite" = 1 ]; then grep -q 'sqlite3' "$TMP/be-t" || named=0
else grep -q 'sqlite3' "$TMP/be-t" && named=0; fi
if [ "$named" = 1 ]; then
    PASS=$((PASS+1)); echo "ok - two libs: missing tesseract blames tesseract only"
else
    FAIL=$((FAIL+1)); echo "FAIL - two libs: missing tesseract blames tesseract only (rc=$tess_rc)"; cat "$TMP/be-t"
fi

# محاكاة غياب sqlite: الرسالة تسمّي sqlite، ولا تتّهم tesseract الموجودة
cat > "$TMP/cc-no-sqlite.sh" <<EOF
#!/bin/sh
case " \$* " in
  *"libsqlite3.so"*|*"-lsqlite3 "*) echo "cannot find -l:libsqlite3.so.0" >&2; exit 1;;
esac
exec "$REAL_CC" "\$@"
EOF
chmod +x "$TMP/cc-no-sqlite.sh"
TIBYAN_CC="$TMP/cc-no-sqlite.sh" "$TIBYAN" build "$TMP/both.tbn" -o "$TMP/both-s" 2>"$TMP/be-s"
sqlite_rc=$?
want_tess=0; [ "$have_tess" = 0 ] && want_tess=1
named=1
[ $sqlite_rc -ne 0 ] || named=0
grep -q 'sqlite3' "$TMP/be-s" || named=0
if [ "$want_tess" = 1 ]; then grep -q 'tesseract' "$TMP/be-s" || named=0
else grep -q 'tesseract' "$TMP/be-s" && named=0; fi
if [ "$named" = 1 ]; then
    PASS=$((PASS+1)); echo "ok - two libs: missing sqlite blames sqlite only"
else
    FAIL=$((FAIL+1)); echo "FAIL - two libs: missing sqlite blames sqlite only (rc=$sqlite_rc)"; cat "$TMP/be-s"
fi

else
    echo "skip - two libs link flags (no C compiler)"
fi

expect_ok "web library builds a page" "<button class='رئيسي'>اضغط</button>" 'استورد "ويب"
اعرض زر("اضغط"، {"class": "رئيسي"})'
expect_ok "tcp server and client" "مرحبا" 'استورد "شبكة"
متغير خادم: صحيح = افتح_منفذ(٠)
متغير منفذ: صحيح = منفذ_المقبس(خادم)
متغير عميل: صحيح = اتصل_بمنفذ("127.0.0.1"، منفذ)
متغير اتصال: صحيح = انتظر_اتصال(خادم)
أرسل_نص(عميل، "مرحبا")
اعرض استقبل_نص(اتصال)
أغلق_مقبس(عميل)
أغلق_مقبس(اتصال)
أغلق_مقبس(خادم)'
expect_ok "split into characters" "٥" 'استورد "نصوص"
استورد "مجموعات"
اعرض طول_قائمة(تقسيم_نص("تبيان"، ""))'
expect_ok "hamza in variable names" "٥" 'متغير سؤال: صحيح = 5
اطبع(سوال)'
expect_ok "tashkeel in variable names" "٧" 'متغير سَ: صحيح = 7
اطبع(س)'
expect_ok "hamza in struct and field names" "٣" 'بنية نقطه { س: صحيح }
متغير ن = نقطة(3)
اطبع(ن.س)'
expect_ok "hamza in keyword" "١" 'متغير س: صحيح = 1
لو (س == 1) { اطبع(س) }'
expect_ok "enum" "١" 'تعداد لون { أحمر، أخضر، أزرق }
اطبع(أخضر)'
expect_ok "map" '{"الاسم": "أحمد", "العمر": ٣٠}
أحمد' 'متغير ش = {"الاسم": "أحمد", "العمر": 30}
اطبع(ش)
اطبع(ش["الاسم"])'
expect_ok "slice negative" "٥
[٢, ٣]" 'متغير ق = [1, 2, 3, 4, 5]
اطبع(ق[-1])
اطبع(ق[1..3])'
expect_ok "try catch" "التقطت" 'حاول { متغير س = 1 / 0 اطبع(س) } التقط (رسالة) { اطبع("التقطت") }'
expect_ok "interp string" "أهلًا محمد ٢٥" 'متغير اسم = "محمد"
اطبع($"أهلًا {اسم} {20 + 5}")'
expect_ok "arabic logic" "صح" 'اطبع(صح و خطأ أو ليس خطأ)'
expect_ok "arc no leak" "٠" 'دالة اصنع(س: نص) -> نص { أرجع س + "!" }
متغير ع = 0
طالما (ع < 1000) { متغير م = اصنع("أ") متغير ق = [م, م] ع++ }
اطبع(ذاكرة_حية())'
expect_ok "tibyan stdlib" "١٢٠" 'استورد "رياضيات"
اطبع(مضروب(5))'
expect_ok "ffi" "٧" 'خارجي دالة قيمة_مطلقة(س: صحيح) -> صحيح = "labs"
اطبع(قيمة_مطلقة(-7))'
expect_ok "sha256" "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" 'استورد "تشفير"
اطبع(بصمة_شا256("abc"))'
expect_ok "json csv" "أحمد
[\"أ\", \"ب\"]" 'استورد "بيانات"
اطبع(جيسون_قيمة("{\"name\": \"أحمد\"}", "name"))
اطبع(سطر_بيانات("أ,ب"))'
expect_err "break outside" 'كسر' "خارج"
expect_err "struct field" 'بنية ن { س: صحيح }
متغير ع = ن(1)
اطبع(ع.ص)' "حقل"

# ---- عيوب مُصلحة: دوائر ARC، تكرار لا نهائي، مسار طويل ----
expect_ok "arc cycle dict" "٠" 'لكل ع في 1..50000 { متغير ق: قاموس = {} ق["نفسي"] = ق }
اطبع(ذاكرة_حية())'
expect_ok "arc cycle mutual" "٠" 'استورد "مجموعات"
لكل ع في 1..20000 { متغير أ: قائمة = [1] متغير ب: قاموس = {} ب["أ"] = أ أضف(أ, ب) }
اطبع(ذاكرة_حية())'
expect_ok "arc cycle live kept" "٤٢
صح" 'متغير ق: قاموس = {}
ق["نفسي"] = ق
ق["قيمة"] = 42
اطبع(ق["قيمة"])
اطبع(ذاكرة_حية() > 0)'
expect_err "infinite recursion" 'دالة ف(س: صحيح) -> صحيح { لو (س < 0) { أرجع 0 } أرجع ف(س + 1) }
اطبع(ف(0))' "عمق النداء"
expect_ok "deep recursion ok" "١٥٠٠
اتمسك
١٠٠" 'دالة عد(س: صحيح) -> صحيح { لو (س == 0) { أرجع 0 } أرجع 1 + عد(س - 1) }
اطبع(عد(1500))
حاول { اطبع(عد(100000)) } التقط (خ) { اطبع("اتمسك") }
اطبع(عد(100))'

# مسار أطول من 1024: خطأ عربي واضح لا فيضان مخزن
LONG="$(python3 -c "print('a'*1100 + '.tbn')")"
if "$TIBYAN" build "$LONG" --target windows 2>"$TMP/err"; then
    FAIL=$((FAIL+1)); echo "FAIL - long path should error"
elif grep -q "المسار أطول" "$TMP/err"; then
    PASS=$((PASS+1)); echo "ok - long path bounded"
else
    FAIL=$((FAIL+1)); echo "FAIL - long path wrong error"; cat "$TMP/err"
fi


# ---- البلوك ٠: إصدار وترخيص وتثبيت ----
if [ "$("$TIBYAN" --version)" = "تبيان $(cat VERSION)" ] && \
   [ "$(cat VERSION)" = "0.1.0-alpha" ]; then
    PASS=$((PASS+1)); echo "ok - version file and --version"
else FAIL=$((FAIL+1)); echo "FAIL - version"; "$TIBYAN" --version; cat VERSION; fi
if grep -q "MIT License" LICENSE && grep -q "محمد ياسر" LICENSE && \
   grep -q "LICENSE" README.md && [ -f man/tibyan.1 ] && \
   grep -q "Ctrl+D" man/tibyan.1; then
    PASS=$((PASS+1)); echo "ok - license and arabic man page"
else FAIL=$((FAIL+1)); echo "FAIL - license/man"; fi
if make install DESTDIR="$TMP/inst" PREFIX=/usr >/dev/null 2>&1 && \
   [ -x "$TMP/inst/usr/bin/tibyan" ] && \
   [ -f "$TMP/inst/usr/share/man/man1/tibyan.1" ] && \
   [ "$("$TMP/inst/usr/bin/tibyan" --version)" = "تبيان 0.1.0-alpha" ]; then
    PASS=$((PASS+1)); echo "ok - make install binary and man"
else FAIL=$((FAIL+1)); echo "FAIL - make install"; fi
if TIBYAN_PREFIX="$TMP/prefix" sh install.sh >/dev/null 2>&1 && \
   [ "$("$TMP/prefix/bin/tibyan" --version)" = "تبيان 0.1.0-alpha" ]; then
    PASS=$((PASS+1)); echo "ok - install script"
else FAIL=$((FAIL+1)); echo "FAIL - install script"; fi

# ---- قاعدة الأرقام: عربية وغربية ومختلطة، الناتج نفسه بالضبط ----
printf 'اطبع(٤٢ + ٣٫٥)\n' > "$TMP/ar.tbn"
printf 'اطبع(42 + 3.5)\n' > "$TMP/we.tbn"
printf 'اطبع(٤2 + 3٫٥)\n' > "$TMP/mix.tbn"
out_ar="$("$TIBYAN" run "$TMP/ar.tbn" 2>/dev/null)"
out_we="$("$TIBYAN" run "$TMP/we.tbn" 2>/dev/null)"
out_mix="$("$TIBYAN" run "$TMP/mix.tbn" 2>/dev/null)"
if [ "$out_ar" = "٤٥٫٥" ] && [ "$out_ar" = "$out_we" ] && \
   [ "$out_ar" = "$out_mix" ]; then
    PASS=$((PASS+1)); echo "ok - arabic western mixed digits identical"
else FAIL=$((FAIL+1)); echo "FAIL - digits [$out_ar][$out_we][$out_mix]"; fi
expect_ok "thousands percent hex arabic" "١٠٠٠
٠٫٥
٢١" 'اطبع(١٬٠٠٠)
اطبع(٥٠٪)
اطبع(٠x١٠ + ٠b١٠١)'
expect_ok "print digits switch" "42
٤٢" 'أرقام_غربية()
اطبع(42)
أرقام_عربية()
اطبع(42)'
expect_err "json arabic digits rejected" 'استورد "بيانات"
اطبع(جيسون_قيمة("{\"x\": ٤٢}", "x"))' "حوّل أرقام ملف البيانات"
expect_err "csv arabic digits rejected" 'استورد "بيانات"
اطبع(سطر_بيانات("أ,٤٢"))' "حوّل أرقام ملف البيانات"

# ---- البلوك ١: دوائر بكل الأشكال ----
expect_ok "cycle spec program" "٠" 'متغير ع: صحيح = 0
طالما (ع < 50000) {
    متغير ق: قاموس = {}
    ق["نفسي"] = ق
    ع = ع + 1
}
اطبع(ذاكرة_حية())'
expect_ok "cycle list itself" "٠" 'استورد "مجموعات"
لكل ع في ١..٢٠٠٠٠ {
  متغير ق: قائمة = [١]
  أضف(ق، ق)
}
اطبع(ذاكرة_حية())'
expect_ok "cycle two objects" "٠" 'استورد "مجموعات"
لكل ع في ١..٢٠٠٠٠ {
  متغير أ: قائمة = [١]
  متغير ب: قائمة = [٢]
  أضف(أ، ب)
  أضف(ب، أ)
}
اطبع(ذاكرة_حية())'
expect_ok "cycle through struct" "٠" 'استورد "مجموعات"
بنية عقدة { قيمة: صحيح، رابط: أي }
لكل ع في ١..٢٠٠٠٠ {
  متغير ق: قاموس = {}
  ق["نفسي"] = ق
  متغير ن = عقدة(١، ق)
  متغير مؤقت = ن.قيمة
}
اطبع(ذاكرة_حية())'

expect_ok "struct arc no leak" "٠
٠" 'بنية عقدة { اسم: نص }
دالة اصنع() -> عقدة { أرجع عقدة("س") }
لكل ع في ١..١٠٠٠ {
  متغير ن = اصنع()
  متغير م = ن.اسم
}
اطبع(ذاكرة_حية())
لكل ع في ١..١٠٠٠ {
  متغير ن = عقدة("س")
  متغير م = ن.اسم
}
اطبع(ذاكرة_حية())'

# ---- البلوك ١: أخطاء تشغيل بالملف والسطر العربي والدالة والإصلاح ----
# expect_runtime <name> <source> <pattern1> <pattern2>
expect_runtime() {
    name="$1"; src="$2"; pat1="$3"; pat2="$4"
    printf '%s\n' "$src" > "$TMP/rt.tbn"
    migrate "$TMP/rt.tbn"
    if "$TIBYAN" run "$TMP/rt.tbn" >"$TMP/out" 2>"$TMP/err"; then
        FAIL=$((FAIL+1)); echo "FAIL - $name (should error)"
    elif grep -q "$pat1" "$TMP/err" && grep -q "$pat2" "$TMP/err" && \
         grep -q "في السطر" "$TMP/err" && grep -q "الإصلاح:" "$TMP/err" && \
         grep -q "rt.tbn" "$TMP/err"; then
        PASS=$((PASS+1)); echo "ok - $name"
    else
        FAIL=$((FAIL+1)); echo "FAIL - $name"; cat "$TMP/err"
    fi
}
expect_runtime "runtime overflow loc" 'دالة جمع(أ: صحيح، ب: صحيح) -> صحيح {
  أرجع أ + ب
}
اطبع(جمع(9223372036854775807، ١))' "في دالة جمع" "فيضان عدد صحيح"
expect_runtime "runtime div0 loc" 'اطبع(١)
اطبع(١ / ٠)' "في السطر ٢" "قسمة على صفر"
expect_runtime "runtime nan loc" 'اطبع((-١٫٠) ^ ٠٫٥)' "غير منتهية" "NaN"
expect_runtime "runtime index loc" 'متغير ق = [١، ٢]
اطبع(ق[٥])' "فهرس قائمة خارج النطاق: الفهرس ٥ وطول القائمة ٢" "في دالة الرئيسية"
expect_runtime "runtime null loc" 'متغير س: أي = عدم
اطبع(س + ١)' "قيمة «عدم»" "ليست «عدم»"
expect_runtime "runtime depth loc" 'دالة عد(ن: صحيح) -> صحيح { أرجع عد(ن + ١) }
اطبع(عد(٠))' "في دالة عد" "عمق النداء الحد الأقصى (٢٠٤٨)"
expect_ok "depth limit configurable" "٢٠٤٨
٥٠٠٠" 'اطبع(حد_عمق_النداء(٥٠٠٠))
اطبع(حد_عمق_النداء(٢٠٤٨))'
expect_ok "null prints" "عدم" 'اطبع(عدم)'

# ---- التشكيل لا يغيّر الكلمات المحجوزة ----
expect_ok "diacritics ignored in keywords" "٧" 'داله ف() صحيح:
    أعد ٧
اطبع(ف())'
expect_ok "diacritics ignored in declarations" "٩" 'متغيّر س = ٩
اطبع(س)'

# ---- «الراجع» هي كلمة الإرجاع، والمنسّق يوحّدها ----
expect_ok "canonical return keyword" "٧" 'دالة ف() صحيح:
    الراجع ٧
اعرض(ف())'


# ---- تحويل النص إلى عدد يقبل الأرقام العربية والغربية ----
expect_ok "arabic digits to int" "١٢٣" 'اجلب "نصوص"
اعرض(نص_إلى_صحيح("١٢٣"))'
expect_ok "western digits to int" "١٢٣" 'اجلب "نصوص"
اعرض(نص_إلى_صحيح("123"))'
expect_ok "arabic decimal separator" "١٢٣٫٥" 'اجلب "نصوص"
اعرض(نص_إلى_رقم("١٢٣٫٥"))'

# ---- البلوك ١: المحلل يبلّغ حتى ثلاثة أخطاء ----
printf 'متغير أ: صحيح =\nمتغير ب: صحيح =\nمتغير ج: صحيح =\n' > "$TMP/three.tbn"
if "$TIBYAN" check "$TMP/three.tbn" 2>"$TMP/err"; then
    FAIL=$((FAIL+1)); echo "FAIL - parser three errors (should error)"
elif [ "$(grep -c 'خطأ في ملف' "$TMP/err")" = "3" ] && \
     grep -q "في السطر ١" "$TMP/err" && grep -q "في السطر ٢" "$TMP/err" && \
     grep -q "في السطر ٣" "$TMP/err"; then
    PASS=$((PASS+1)); echo "ok - parser reports three errors"
else FAIL=$((FAIL+1)); echo "FAIL - parser three errors"; cat "$TMP/err"; fi
printf 'دالة ف() -> صحيح {\nمتغير أ: صحيح =\nمتغير ب: صحيح =\nأرجع ١\n}\nاطبع(ف())\n' > "$TMP/two.tbn"
if "$TIBYAN" check "$TMP/two.tbn" 2>"$TMP/err"; then
    FAIL=$((FAIL+1)); echo "FAIL - parser block recovery (should error)"
elif [ "$(grep -c 'خطأ في ملف' "$TMP/err")" = "2" ]; then
    PASS=$((PASS+1)); echo "ok - parser recovers inside block"
else FAIL=$((FAIL+1)); echo "FAIL - parser block recovery"; cat "$TMP/err"; fi

# ---- البلوك ٢: المنسّق ----
cat > "$TMP/unfmt.tbn" <<'EOF'
# تعليق محفوظ
دالة جمع(أ:صحيح،ب:صحيح)   صحيح:
      أرجع أ+ب
متغير س   =   جمع(20,22)
لو س>10:
        اطبع(س)
وإلا:
        اطبع(0)
EOF
out_before="$("$TIBYAN" run "$TMP/unfmt.tbn" 2>/dev/null)"
"$TIBYAN" fmt "$TMP/unfmt.tbn" 2>"$TMP/err"
cp "$TMP/unfmt.tbn" "$TMP/unfmt1.tbn"
"$TIBYAN" fmt "$TMP/unfmt.tbn" 2>>"$TMP/err"
out_after="$("$TIBYAN" run "$TMP/unfmt.tbn" 2>/dev/null)"
# الملف قبل التنسيق لا يعمل (بادئة ٦ مسافات)، وبعده يعمل ويطبع ٤٢
if cmp -s "$TMP/unfmt.tbn" "$TMP/unfmt1.tbn" && \
   [ -z "$out_before" ] && [ "$out_after" = "٤٢" ] && \
   grep -q "# تعليق محفوظ" "$TMP/unfmt.tbn" && \
   grep -q "جمع(٢٠، ٢٢)" "$TMP/unfmt.tbn" && \
   "$TIBYAN" fmt "$TMP/unfmt.tbn" --check; then
    PASS=$((PASS+1)); echo "ok - fmt idempotent preserves comments and output"
else FAIL=$((FAIL+1)); echo "FAIL - fmt"; cat "$TMP/unfmt.tbn" "$TMP/err"; fi
for ex in main basics helper bench doc_example runtime_safety مقبس-ويب; do
    if "$TIBYAN" fmt "examples/$ex.tbn" --check >/dev/null 2>&1; then
        PASS=$((PASS+1)); echo "ok - fmt check examples/$ex.tbn"
    else FAIL=$((FAIL+1)); echo "FAIL - fmt check examples/$ex.tbn"; fi
done

# ---- البلوك ٢: التوثيق ----
mkdir -p "$TMP/docdir"
cat > "$TMP/docdir/حساب.tbn" <<'EOF'
### يجمع عددين.
### مثال: اطبع(جمع(٢، ٣))
دالة جمع(أ: صحيح، ب: صحيح) -> صحيح { أرجع أ + ب }
دالة ضعف(س: صحيح) -> صحيح { أرجع س * ٢ }
EOF
if "$TIBYAN" doc "$TMP/docdir" -o "$TMP/ref.md" && \
   grep -q "## وحدة: حساب" "$TMP/ref.md" && \
   grep -q "### جمع" "$TMP/ref.md" && grep -q "### ضعف" "$TMP/ref.md" && \
   grep -q "يجمع عددين" "$TMP/ref.md" && \
   grep -q "اطبع(جمع(٢، ٣))" "$TMP/ref.md" && \
   grep -q "دالة ضعف(س: صحيح) -> صحيح" "$TMP/ref.md"; then
    PASS=$((PASS+1)); echo "ok - doc builds arabic reference"
else FAIL=$((FAIL+1)); echo "FAIL - doc"; cat "$TMP/ref.md" 2>/dev/null; fi

# ---- البلوك ٢: المراقبة تعيد البناء عند تغيير مستورَد ----
mkdir -p "$TMP/watchtest"
printf 'دالة قيمة() -> صحيح { أرجع ١ }\n' > "$TMP/watchtest/helper.tbn"
printf 'استورد "helper"\nاطبع(قيمة())\n' > "$TMP/watchtest/main.tbn"
migrate "$TMP/watchtest/helper.tbn" "$TMP/watchtest/main.tbn"
"$TIBYAN" watch "$TMP/watchtest/main.tbn" --interval-ms 100 \
    >"$TMP/watch.out" 2>&1 &
WATCH_PID=$!
sleep 2
printf 'دالة قيمة() صحيح:\n    أرجع ٢\n' > "$TMP/watchtest/helper.tbn"
sleep 3
kill "$WATCH_PID" 2>/dev/null
wait "$WATCH_PID" 2>/dev/null
if grep -q "^١$" "$TMP/watch.out" && grep -q "^٢$" "$TMP/watch.out"; then
    PASS=$((PASS+1)); echo "ok - watch rebuilds on import change"
else FAIL=$((FAIL+1)); echo "FAIL - watch"; cat "$TMP/watch.out"; fi

# ---- البلوك ٢: الجلسة تحفظ الحالة والأوامر ----
printf 'دالة قيمة() -> صحيح { أرجع ٧ }\n' > "$TMP/repl_helper.tbn"
migrate "$TMP/repl_helper.tbn"
repl_out="$(printf 'متغير س = ٤٠\nس + ٢\nس * ٢\n:تحميل %s\nقيمة()\n:تصفير\nمتغير ص = ٥\nص\n:خروج\n' \
    "$TMP/repl_helper.tbn" | "$TIBYAN" repl 2>"$TMP/err")"
if [ "$repl_out" = "٤٢
٨٠
٧
٥" ]; then
    PASS=$((PASS+1)); echo "ok - repl keeps state load clear exit"
else FAIL=$((FAIL+1)); echo "FAIL - repl [$repl_out]"; cat "$TMP/err"; fi

# ---- البلوك ٢: المحرر Ctrl+D واللصق عبر PTY ----
if python3 - "$TIBYAN" "$TMP" <<'PYEOF'
import os, pty, select, sys, time
tibyan, tmp = sys.argv[1], sys.argv[2]
path = os.path.join(tmp, "edit_test.tbn")
open(path, "w").close()
pid, fd = pty.fork()
if pid == 0:
    os.execv(os.path.abspath(tibyan), [tibyan, "edit", path])
def drain():
    out = b""
    while True:
        r, _, _ = select.select([fd], [], [], 0.3)
        if not r:
            break
        try:
            d = os.read(fd, 65536)
        except OSError:
            break
        if not d:
            break
        out += d
    return out
time.sleep(0.3); drain()
os.write(fd, "اطبع(42.5)".encode()); time.sleep(0.3); drain()
os.write(fd, b"\x04"); time.sleep(0.2)          # Ctrl+D: إيقاف التحويل
status = drain()
assert "غربية".encode() in status, "status bar must show western mode"
os.write(fd, b"\r42"); time.sleep(0.3); drain()
os.write(fd, b"\x1b[200~99\x1b[201~"); time.sleep(0.3); drain()  # لصق
os.write(fd, b"\x13"); time.sleep(0.3); drain()  # Ctrl+S
os.write(fd, b"\x18"); time.sleep(0.3); drain()  # Ctrl+X
os.waitpid(pid, 0)
content = open(path, encoding="utf-8").read()
assert content == "اطبع(٤٢٫٥)\n4299\n", repr(content)
PYEOF
then
    PASS=$((PASS+1)); echo "ok - editor Ctrl+D digit conversion and paste"
else FAIL=$((FAIL+1)); echo "FAIL - editor pty"; fi

# ---- أمثلة البلوكات تعمل ----
for ex in numbers runtime_safety doc_example; do
    if "$TIBYAN" run "examples/$ex.tbn" >/dev/null 2>"$TMP/err"; then
        PASS=$((PASS+1)); echo "ok - example $ex runs"
    else FAIL=$((FAIL+1)); echo "FAIL - example $ex"; cat "$TMP/err"; fi
done


# ---- بي_دي_إف: استخراج النص من PDF ----
# العينات في tests/samples (أو TIBYAN_PDF_SAMPLES). غيابها يعني تخطيًا نظيفًا
# لا فشلًا: المستودع لا يحمل ملفات PDF كبيرة.
PDF_DIR="${TIBYAN_PDF_SAMPLES:-tests/samples}"

pdf_run() { # pdf_run <source> -> يطبع مخرجات البرنامج
    printf '%s\n' "$1" > "$TMP/p.tbn"
    "$TIBYAN" run "$TMP/p.tbn" 2>"$TMP/perr"
}

# ١) ملف غير موجود: مقبض صفر ورسالة واضحة، بلا انهيار
out="$(pdf_run 'استورد "بي_دي_إف"
متغير م: صحيح = افتح_مستند("/tmp/لا-يوجد-هذا-الملف.pdf")
اطبع(م)
اطبع(خطأ_المستند(م))')"
if [ "$(printf '%s\n' "$out" | head -1)" = "٠" ] && printf '%s' "$out" | grep -q "لا يمكن قراءة الملف"; then
    PASS=$((PASS+1)); echo "ok - pdf: missing file gives 0 and a clear error"
else FAIL=$((FAIL+1)); echo "FAIL - pdf missing file (out=[$out])"; cat "$TMP/perr"; fi

# ٢) ملف ليس PDF: خطأ صريح لا نتيجة فارغة
printf 'hello\n' > "$TMP/notpdf.pdf"
out="$(pdf_run "استورد \"بي_دي_إف\"
متغير م: صحيح = افتح_مستند(\"$TMP/notpdf.pdf\")
اطبع(م)
اطبع(خطأ_المستند(م))")"
if [ "$(printf '%s\n' "$out" | head -1)" = "٠" ] && printf '%s' "$out" | grep -q "ليس PDF"; then
    PASS=$((PASS+1)); echo "ok - pdf: non-PDF file is reported, not silently empty"
else FAIL=$((FAIL+1)); echo "FAIL - pdf non-PDF (out=[$out])"; cat "$TMP/perr"; fi

# ٣) عينة إنجليزية حقيقية: صفحة واحدة ونصها معروف
if [ -f "$PDF_DIR/en.pdf" ]; then
    out="$(pdf_run "استورد \"بي_دي_إف\"
استورد \"نصوص\"
متغير م: صحيح = افتح_مستند(\"$PDF_DIR/en.pdf\")
اطبع(عدد_الصفحات(م))
اطبع(نص_الصفحة(م، ١))")"
    if printf '%s' "$out" | head -1 | grep -q "١" && printf '%s' "$out" | grep -q "Dummy PDF file"; then
        PASS=$((PASS+1)); echo "ok - pdf: English sample extracts its text"
    else FAIL=$((FAIL+1)); echo "FAIL - pdf English sample (out=[$out])"; cat "$TMP/perr"; fi
else
    echo "skip - pdf English sample absent ($PDF_DIR/en.pdf)"
fi

# ٤) عينة عربية حقيقية: عدد الصفحات، ونص عربي منطقي بلا محارف اتجاه
if [ -f "$PDF_DIR/ar.pdf" ]; then
    out="$(pdf_run "استورد \"بي_دي_إف\"
استورد \"نصوص\"
متغير م: صحيح = افتح_مستند(\"$PDF_DIR/ar.pdf\")
اطبع(عدد_الصفحات(م))
متغير ن: نص = نص_الصفحة(م، ١)
اطبع(يحتوي_نص(ن، \"مصر\"))
اطبع(يحتوي_نص(ن، \"جمهورية\"))")"
    if printf '%s' "$out" | grep -qx "٤٥" && printf '%s' "$out" | grep -qx "صح"; then
        PASS=$((PASS+1)); echo "ok - pdf: Arabic sample gives 45 pages and Arabic text"
    else FAIL=$((FAIL+1)); echo "FAIL - pdf Arabic sample (out=[$out])"; cat "$TMP/perr"; fi
    if printf '%s' "$out" | grep -q "‏\|‎\|‪\|‬"; then
        FAIL=$((FAIL+1)); echo "FAIL - pdf: output carries bidi control characters"
    else
        PASS=$((PASS+1)); echo "ok - pdf: no bidi control characters in output"
    fi
else
    echo "skip - pdf Arabic sample absent ($PDF_DIR/ar.pdf)"
fi

# ٥) مستند ممسوح (صور بلا طبقة نص): يقولها صريحًا لا نصًا فارغًا
if [ -f "$PDF_DIR/scan.pdf" ]; then
    out="$(pdf_run "استورد \"بي_دي_إف\"
استورد \"نصوص\"
متغير م: صحيح = افتح_مستند(\"$PDF_DIR/scan.pdf\")
اطبع(حالة_النص(م))
اطبع(خطأ_المستند(م))")"
    if printf '%s' "$out" | head -1 | grep -q "ممسوح" && printf '%s' "$out" | grep -q "OCR"; then
        PASS=$((PASS+1)); echo "ok - pdf: scanned document is reported as needing OCR"
    else FAIL=$((FAIL+1)); echo "FAIL - pdf scanned detection (out=[$out])"; cat "$TMP/perr"; fi
else
    echo "skip - pdf scanned sample absent ($PDF_DIR/scan.pdf)"
fi

# ٦) التصدير: txt و jsonl و md يُكتبون فعلًا وبعدد الصفحات الصحيح
if [ -f "$PDF_DIR/en.pdf" ]; then
    out="$(pdf_run "استورد \"بي_دي_إف\"
استورد \"نصوص\"
استورد \"ملفات\"
متغير م: صحيح = افتح_مستند(\"$PDF_DIR/en.pdf\")
اطبع(احفظ_نص(م، \"$TMP/o.txt\"، \"txt\"))
اطبع(احفظ_نص(م، \"$TMP/o.jsonl\"، \"jsonl\"))
اطبع(احفظ_نص(م، \"$TMP/o.md\"، \"md\"))")"
    if [ "$(printf '%s\n' "$out" | tr '\n' ' ')" = "صح صح صح " ] \
       && grep -q "Dummy PDF file" "$TMP/o.txt" \
       && grep -q '"page": 1' "$TMP/o.jsonl" \
       && grep -q "^# صفحة" "$TMP/o.md"; then
        PASS=$((PASS+1)); echo "ok - pdf: txt/jsonl/md exports are written"
    else FAIL=$((FAIL+1)); echo "FAIL - pdf exports (out=[$out])"; cat "$TMP/perr"; ls -l "$TMP" | head; fi
else
    echo "skip - pdf export test absent sample"
fi


# ٧) المرشحات الجديدة والجداول والسطر المختلط: برنامج واحد لكل الحالات
# (كل تشغيل لتبيان يستغرق ثواني، فنجمع الحالات في برنامج واحد)
FIX="$TMP/fix"
if command -v python3 >/dev/null 2>&1 && python3 tests/pdf_fixtures.py "$FIX" >/dev/null 2>&1; then
    out="$(pdf_run "استورد \"بي_دي_إف\"
دالة اقرأ(مسار: نص) نص:
    متغير م: صحيح = افتح_مستند(مسار)
    الراجع نص_الصفحة(م، ١)
اطبع(\"LZW:\" + اقرأ(\"$FIX/lzw.pdf\"))
اطبع(\"A85:\" + اقرأ(\"$FIX/a85.pdf\"))
اطبع(\"RL:\" + اقرأ(\"$FIX/rl.pdf\"))
متغير م٢: صحيح = افتح_مستند(\"$FIX/unk.pdf\")
متغير ن٢: نص = نص_الصفحة(م٢، ١)
اطبع(\"UNK:\" + خطأ_المستند(م٢))
اطبع(\"TABLE:\" + اقرأ(\"$FIX/table.pdf\"))
اطبع(\"MIXED:\" + اقرأ(\"$FIX/mixed.pdf\"))")"
    check() { # check <name> <pattern>
        if printf '%s\n' "$out" | grep -q "$2"; then
            PASS=$((PASS+1)); echo "ok - pdf: $1"
        else FAIL=$((FAIL+1)); echo "FAIL - pdf $1 (out=[$out])"; cat "$TMP/perr"; fi
    }
    check "LZW filter decodes" "^LZW:LZW filter works"
    check "ASCII85 filter decodes" "^A85:ASCII85 filter works"
    check "RunLength filter decodes" "^RL:RunLength filter works"
    check "unknown filter names itself in a clear error" "^UNK:مرشح ضغط غير مدعوم في المستند: FooDecode"
    check "table cells are separated into lines" "^TABLE:Cell one"
    check "mixed Arabic line comes out in logical order" "^MIXED:مب"
    if [ "$(printf '%s\n' "$out" | grep -c 'Cell')" = "3" ]; then
        PASS=$((PASS+1)); echo "ok - pdf: table row yields one line per cell"
    else FAIL=$((FAIL+1)); echo "FAIL - pdf table two lines (out=[$out])"; fi
else
    echo "skip - pdf filter/table fixtures (no python3)"
fi

echo "---"
echo "passed: $PASS, failed: $FAIL"
[ "$FAIL" -eq 0 ]
