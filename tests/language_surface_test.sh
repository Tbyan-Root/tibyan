#!/bin/sh
# اختبار سطح اللغة الكامل: ملف واحد يمرّ على كل ما في دليل/مواصفات-اللغة.md
# وعلى المكتبات الجديدة (قاعدة، خيوط، بي_دي_إف، كاتب PNG)، ويحرس أخطاء
# الترجمة التي وُجدت فعلًا حتى لا ترجع.
# التشغيل: sh tests/language_surface_test.sh ./tibyan
set -u
TIBYAN="${1:-./tibyan}"
REPO="$(cd "$(dirname "$TIBYAN")" && pwd)"
# مسار مطلق: بعض الاختبارات تغيّر المجلد الحالي
TIBYAN_ABS="$REPO/$(basename "$TIBYAN")"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
PASS=0; FAIL=0

pass() { PASS=$((PASS+1)); echo "ok - $1"; }
fail() { FAIL=$((FAIL+1)); echo "FAIL - $1 $2"; }

# expect_ok <name> <expected-output> <source>
expect_ok() {
    printf '%s\n' "$3" > "$TMP/t.tbn"
    out="$("$TIBYAN" run "$TMP/t.tbn" 2>"$TMP/err")"
    rc=$?
    if [ $rc -eq 0 ] && [ "$out" = "$2" ]; then
        pass "$1"
    else
        fail "$1" "(rc=$rc out=[$out] expected=[$2])"
        sed -n '1,3p' "$TMP/err"
    fi
}

# expect_err <name> <source> [stderr-pattern]
expect_err() {
    printf '%s\n' "$2" > "$TMP/t.tbn"
    out="$("$TIBYAN" run "$TMP/t.tbn" 2>"$TMP/err")"
    rc=$?
    if [ $rc -ne 0 ] && grep -q "${3:-خطأ}" "$TMP/err"; then
        pass "$1"
    else
        fail "$1" "(rc=$rc out=[$out] wanted error matching [${3:-خطأ}])"
        sed -n '1,3p' "$TMP/err"
    fi
}

# expect_rc <name> <wanted-exit-code> <source-file>
# يحرس الانهيار الصامت: أي ١٣٩ في أي مكان يفشل الاختبار
expect_rc() {
    "$TIBYAN" run "$3" >"$TMP/out" 2>"$TMP/err"
    rc=$?
    if [ "$rc" = "$2" ]; then
        pass "$1"
    else
        fail "$1" "(rc=$rc wanted=$2)"
        sed -n '1,3p' "$TMP/err"
    fi
}

echo "== الأعداد =="
expect_ok "numbers arabic int" "٤٢" 'اطبع(٤٢)'
expect_ok "numbers western accepted" "٤٢" 'اطبع(42)'
expect_ok "numbers mixed in one expression" "٣" 'اطبع(1 + ٢)'
expect_ok "numbers hex" "٣١" 'اطبع(0x1F)'
expect_ok "numbers binary" "١٠" 'اطبع(0b1010)'
expect_ok "numbers thousands separator" "١٢٣٤٥" 'اطبع(١٢٬٣٤٥)'
expect_ok "numbers percent suffix" "٠٫٥" 'اطبع(٥٠٪)'
expect_ok "numbers int division truncates" "٢" 'اطبع(١٢ / ٥)'
expect_ok "numbers real division" "٢٫٤" 'اطبع(١٢٫٠ / ٥)'
expect_ok "numbers modulo" "١" 'اطبع(٧ % ٣)'
expect_ok "numbers power" "١٠٢٤" 'اطبع(٢ ^ ١٠)'
expect_ok "numbers power right assoc" "٥١٢" 'اطبع(٢ ^ ٣ ^ ٢)'
expect_ok "numbers min int64" "-٩٢٢٣٣٧٢٠٣٦٨٥٤٧٧٥٨٠٨" 'اطبع(-٩٢٢٣٣٧٢٠٣٦٨٥٤٧٧٥٨٠٨)'
expect_ok "numbers precedence" "١٤" 'اطبع(٢ + ٣ * ٤)'
expect_ok "numbers western output switch" "42" 'أرقام_غربية()
اطبع(٤٢)'
expect_ok "numbers arabic output restored" "٤٢" 'أرقام_غربية()
أرقام_عربية()
اطبع(٤٢)'
expect_err "numbers int overflow error" 'متغير س: صحيح = ٩٢٢٣٣٧٢٠٣٦٨٥٤٧٧٥٨٠٧
اطبع(س + ١)' "فيضان"

echo "== النصوص والاستيفاء =="
expect_ok "strings interpolation" "الطالبة سارة عمرها ٢٢ سنة" 'متغير الاسم: نص = "سارة"
متغير العمر: صحيح = ٢٢
اطبع("الطالبة {الاسم} عمرها {العمر} سنة")'
expect_ok "strings interpolation expression" "الحاصل ٥" 'اطبع("الحاصل {٢ + ٣}")'
expect_ok "strings literal braces" "مفتاح {س} حرفي" 'اطبع("مفتاح {{س}} حرفي")'
expect_ok "strings literal empty braces" "{}" 'اطبع("{{}}")'
expect_ok "strings concat" "أب" 'اطبع("أ" + "ب")'
expect_ok "strings length chars" "٤" 'استورد "نصوص"
اطبع(طول_نص("عربي"))'
expect_ok "strings length bytes" "٨" 'استورد "نصوص"
اطبع(طول_بايتات("عربي"))'
expect_ok "strings escape backslash" 'أ\ب' 'اطبع("أ\\ب")'
expect_ok "strings substring" "مرحبا" 'استورد "نصوص"
اطبع(جزء_نص("مرحبا بالعالم"، ٠، ٥))'
expect_ok "strings replace" "أسج" 'استورد "نصوص"
اطبع(استبدال_نص("أبج"، "ب"، "س"))'
expect_ok "strings split" '["أ", "ب", "ج"]' 'استورد "نصوص"
اطبع(تقسيم_نص("أ،ب،ج"، "،"))'
expect_ok "strings trim" "س" 'استورد "نصوص"
اطبع(قص_نص("  س  "))'
expect_ok "strings upper" "ABC" 'استورد "نصوص"
اطبع(حروف_كبيرة("abc"))'
expect_ok "strings lower" "abc" 'استورد "نصوص"
اطبع(حروف_صغيرة("ABC"))'
expect_ok "strings contains" "صح" 'استورد "نصوص"
اطبع(يحتوي_نص("أبج"، "ب"))'

echo "== القوائم =="
expect_ok "lists index" "١٠" 'متغير ق = [١٠، ٢٠، ٣٠]
اطبع(ق[٠])'
expect_ok "lists negative index" "٣٠" 'متغير ق = [١٠، ٢٠، ٣٠]
اطبع(ق[-١])'
expect_ok "lists slice" "[٢٠, ٣٠]" 'متغير ق = [١٠، ٢٠، ٣٠، ٤٠]
اطبع(ق[١..٣])'
expect_ok "lists push and length" "٤" 'استورد "مجموعات"
متغير ق = [١، ٢، ٣]
أضف(ق، ٤)
اطبع(طول_قائمة(ق))'
expect_ok "lists pop returns last" "٣" 'استورد "مجموعات"
متغير ق = [١، ٢، ٣]
اطبع(احذف_أخير(ق))'
expect_ok "lists contains" "صح" 'استورد "مجموعات"
اطبع(يحتوي_قائمة([١، ٢]، ٢))'
expect_ok "lists sort" "[١, ٢, ٣]" 'استورد "مجموعات"
اطبع(فرز_قائمة([٣، ١، ٢]))'
expect_ok "lists reverse" "[٣, ٢, ١]" 'استورد "مجموعات"
اطبع(عكس_قائمة([١، ٢، ٣]))'
expect_ok "lists join" "١-٢-٣" 'استورد "مجموعات"
اطبع(دمج_قائمة([١، ٢، ٣]، "-"))'
expect_ok "lists remove" "صح" 'استورد "مجموعات"
متغير ق = [١، ٢، ٣]
اطبع(احذف_من_قائمة(ق، ٢))'
expect_err "lists index out of range" 'متغير ق = [١]
اطبع(ق[٥])' "خارج النطاق"

echo "== القواميس =="
expect_ok "maps get" "سارة" 'استورد "مجموعات"
متغير م = {"الاسم": "سارة"}
اطبع(قيمة_قاموس(م، "الاسم"))'
expect_ok "maps contains false" "خطأ" 'استورد "مجموعات"
متغير م = {"الاسم": "سارة"}
اطبع(يحتوي_قاموس(م، "العمر"))'
expect_ok "maps keys" '["أ"]' 'استورد "مجموعات"
اطبع(مفاتيح_قاموس({"أ": ١}))'
expect_ok "maps length" "٢" 'استورد "مجموعات"
اطبع(طول_قاموس({"أ": ١، "ب": ٢}))'
expect_ok "maps delete" "١" 'استورد "مجموعات"
متغير م = {"أ": ١، "ب": ٢}
احذف_قاموس(م، "ب")
اطبع(طول_قاموس(م))'
expect_err "maps missing key raises" 'استورد "مجموعات"
متغير م = {"أ": ١}
اطبع(قيمة_قاموس(م، "لا"))' "خطأ"
expect_ok "maps bracket read with text key" "١" 'متغير م = {"أ": ١}
اطبع(م["أ"])'
expect_ok "maps bracket write with text key" "٢" 'استورد "مجموعات"
متغير م = {"أ": ١}
م["ب"] = ٢
اطبع(طول_قاموس(م))'
expect_err "maps bracket read of missing key raises" 'متغير م = {"أ": ١}
اطبع(م["لا"])' "مفتاح غير موجود"
expect_err "maps bracket needs text key" 'متغير م = {"أ": ١}
اطبع(م[١])' "نصًا"

echo "== العضوية والمقارنة =="
expect_ok "membership list" "صح" 'اطبع(٢ في [١، ٢، ٣])'
expect_ok "membership not in list" "صح" 'اطبع(٥ ليس في [١، ٢، ٣])'
expect_ok "membership in text" "صح" 'اطبع("ب" في "أبج")'
expect_ok "membership in map key" "صح" 'استورد "مجموعات"
متغير م = {"العمر": ١}
اطبع("العمر" في م)'
expect_ok "chained comparison" "صح" 'متغير س: صحيح = ٥
اطبع(١ < س < ١٠)'
expect_ok "chained comparison false" "خطأ" 'متغير س: صحيح = ١٥
اطبع(١ < س < ١٠)'

echo "== البنى والتعدادات =="
expect_ok "structs construct and read" "أساسيات ٣٢٠" 'بنية كتاب:
    العنوان: نص
    الصفحات: صحيح
متغير ك: كتاب = كتاب("أساسيات"، ٣٢٠)
اطبع(ك.العنوان، ك.الصفحات)'
expect_ok "structs field assign" "٤٠٠" 'بنية كتاب:
    العنوان: نص
    الصفحات: صحيح
متغير ك: كتاب = كتاب("أساسيات"، ٣٢٠)
ك.الصفحات = ٤٠٠
اطبع(ك.الصفحات)'
expect_ok "structs in list" "سارة ٩٥
محمد ٨٠" 'بنية طالب:
    الاسم: نص
    الدرجة: صحيح
متغير الطلاب: قائمة = [طالب("سارة"، ٩٥)، طالب("محمد"، ٨٠)]
لكل ط في الطلاب:
    اطبع(ط.الاسم، ط.الدرجة)'
expect_err "structs field type checked" 'بنية كتاب:
    الصفحات: صحيح
متغير ك: كتاب = كتاب("نص")' "يناسب"
expect_ok "enums compare" "صح" 'تعداد فصل:
    صيف
    شتا
متغير ف = صيف
اطبع(ف == صيف)'
expect_ok "enums in switch" "صيف" 'تعداد فصل:
    صيف
    شتا
متغير ف = صيف
طابق ف:
    عندما صيف:
        اطبع("صيف")
    غير_ذلك:
        اطبع("شتا")'

echo "== الدوال =="
expect_ok "functions typed" "٤٢" 'دالة جمع(أ: صحيح، ب: صحيح) صحيح:
    الراجع أ + ب
اطبع(جمع(٢٠، ٢٢))'
expect_ok "functions recursion" "١٢٠" 'دالة عاملي(ن: صحيح) صحيح:
    لو ن <= ١:
        الراجع ١
    الراجع ن * عاملي(ن - ١)
اطبع(عاملي(٥))'
expect_ok "functions any return" "٧" 'دالة مربع(س):
    الراجع س * س
اطبع(مربع(٧) - ٤٢)'
expect_ok "functions no params" "ثابت" 'دالة قيمة() نص:
    الراجع "ثابت"
اطبع(قيمة())'
expect_ok "functions return exits early" "٤" 'دالة أول_زوجي(ق: قائمة) صحيح:
    لكل ع في ق:
        لو ع % ٢ == ٠:
            الراجع ع
    الراجع -١
اطبع(أول_زوجي([١، ٣، ٤]))'
expect_err "functions wrong arg count" 'دالة ف(أ: صحيح) صحيح:
    الراجع أ
اطبع(ف(١، ٢))' "تتوقع"
expect_err "functions param type mismatch" 'دالة ف(أ: صحيح) صحيح:
    الراجع أ
اطبع(ف("نص"))' "يناسب"

echo "== التكرار =="
expect_ok "loops foreach" "٦" 'متغير م: صحيح = ٠
لكل ع في [١، ٢، ٣]:
    م = م + ع
اطبع(م)'
expect_ok "loops while" "١٠" 'متغير س: صحيح = ٠
طالما س < ١٠:
    س = س + ١
اطبع(س)'
expect_ok "loops do while runs once" "١" 'متغير س: صحيح = ٥
كرّر:
    س = س + ١
بينما س < ٠
اطبع(س - ٥)'
expect_ok "loops break" "٦" 'متغير م: صحيح = ٠
لكل ع في [١، ٢، ٣، ٤]:
    لو ع == ٤:
        توقف
    م = م + ع
اطبع(م)'
expect_ok "loops continue" "٧" 'متغير م: صحيح = ٠
لكل ع في [١، ٢، ٣، ٤]:
    لو ع == ٣:
        تابع
    م = م + ع
اطبع(م)'
expect_ok "loops foreach snapshot" "٢" 'استورد "مجموعات"
متغير ق = [١، ٢]
متغير ع: صحيح = ٠
لكل عنصر في ق:
    ع = ع + ١
    أضف(ق، ٩)
اطبع(ع)'
expect_ok "loops nested" "٣" 'متغير م: صحيح = ٠
لكل أ في [١، ٢، ٣]:
    لكل ب في [١، ٢، ٣]:
        لو أ == ب:
            م = م + ١
اطبع(م)'

echo "== الشروط =="
expect_ok "conditions else if" "مراهق" 'متغير العمر: صحيح = ١٥
لو العمر >= ١٨:
    اطبع("بالغ")
وإلا لو العمر >= ١٣:
    اطبع("مراهق")
وإلا:
    اطبع("طفل")'
expect_ok "conditions ternary expression" "ناجح" 'متغير الدرجة: صحيح = ٩٥
متغير التقدير: نص = "ناجح" إذا الدرجة >= ٩٠ وإلا "راسب"
اطبع(التقدير)'
expect_ok "conditions logical ops" "صح" 'اطبع(١ < ٢ و ٣ >= ٣)'
expect_ok "conditions not" "صح" 'اطبع(ليس خطأ)'
expect_ok "conditions short circuit" "خطأ" 'اطبع(خطأ و (١ / ٠ == ١))'
expect_err "conditions need bool" 'لو ١:
    اطبع(١)' "منطقيًا"

echo "== حاول والتقط وتأكد =="
expect_ok "try catch conversion" "فشل" 'استورد "نصوص"
حاول:
    متغير س: صحيح = نص_إلى_صحيح("كلام")
عند_حدوث_خطأ رسالة:
    اطبع("فشل")'
expect_ok "try catch runtime div0" "قسمة" 'حاول:
    متغير س: صحيح = ١ / ٠
    اطبع(س)
عند_حدوث_خطأ رسالة:
    اطبع("قسمة")'
expect_ok "try catch error message" "صح" 'استورد "نصوص"
حاول:
    متغير س: صحيح = نص_إلى_صحيح("كلام")
عند_حدوث_خطأ رسالة:
    اطبع(طول_نص(رسالة) > ٠)'
expect_ok "assert passes" "بعد" 'تأكد(صح، "لا")
اطبع("بعد")'
expect_ok "assert fails and is caught" "صح" 'استورد "نصوص"
حاول:
    تأكد(خطأ، "رسالة الفشل")
عند_حدوث_خطأ رسالة:
    اطبع(يحتوي_نص(رسالة، "رسالة الفشل"))'
expect_ok "try continues after catch" "٢" 'متغير ع: صحيح = ٠
لكل س في [١، ٠، ١]:
    حاول:
        ع = ع + (١ / س)
    عند_حدوث_خطأ رسالة:
        ع = ع + ٠
اطبع(ع)'

echo "== النطاق والثوابت =="
expect_ok "scope const visible in function" "١٠٠" 'ثابت الحد: صحيح = ١٠٠
دالة اقرأ_الحد() صحيح:
    الراجع الحد
اطبع(اقرأ_الحد())'
expect_err "scope top var not visible in function" 'متغير س: صحيح = ١
دالة ف() صحيح:
    الراجع س
اطبع(ف())' "غير معرّف"
expect_err "scope const cannot be reassigned" 'ثابت س: صحيح = ١
س = ٢' "ثابت"
expect_ok "scope local shadows nothing" "٢" 'متغير س: صحيح = ١
دالة ف(س: صحيح) صحيح:
    الراجع س
اطبع(ف(٢))'

echo "== بايتات: الأعداد ↔ بايتات =="
expect_ok "bytes big endian layout" "٤
٠
٠
١" 'استورد "بايتات"
استورد "بي_دي_إف"
متغير ك: نص = بايتات_من_عدد(١، ٤، "كبير")
اطبع(طول_بايتات(ك))
اطبع(بايت_عند(ك، ٠))
اطبع(بايت_عند(ك، ١))
اطبع(بايت_عند(ك، ٣))'
expect_ok "bytes little endian layout" "١
٠
٠" 'استورد "بايتات"
استورد "بي_دي_إف"
متغير ك: نص = بايتات_من_عدد(١، ٤، "صغير")
اطبع(بايت_عند(ك، ٠))
اطبع(بايت_عند(ك، ١))
اطبع(بايت_عند(ك، ٣))'
expect_ok "bytes int32 negative round trip" "-٢" 'استورد "بايتات"
اطبع(عدد_من_بايتات(بايتات_من_عدد(-٢، ٤، "كبير")، ٠، ٤، "كبير"))'
expect_ok "bytes int64 extremes round trip" "٩٢٢٣٣٧٢٠٣٦٨٥٤٧٧٥٨٠٧
-٩٢٢٣٣٧٢٠٣٦٨٥٤٧٧٥٨٠٨" 'استورد "بايتات"
اطبع(عدد_من_بايتات(بايتات_من_عدد(٩٢٢٣٣٧٢٠٣٦٨٥٤٧٧٥٨٠٧، ٨، "كبير")، ٠، ٨، "كبير"))
اطبع(عدد_من_بايتات(بايتات_من_عدد(-٩٢٢٣٣٧٢٠٣٦٨٥٤٧٧٥٨٠٨، ٨، "كبير")، ٠، ٨، "كبير"))'
expect_ok "bytes sign extends one byte" "-١
-١٢٨
١٢٧" 'استورد "بايتات"
اطبع(عدد_من_بايتات(بايتات_من_عدد(-١، ١، "كبير")، ٠، ١، "كبير"))
اطبع(عدد_من_بايتات(بايتات_من_عدد(-١٢٨، ١، "كبير")، ٠، ١، "كبير"))
اطبع(عدد_من_بايتات(بايتات_من_عدد(١٢٧، ١، "كبير")، ٠، ١، "كبير"))'
expect_ok "bytes offset inside text" "٢" 'استورد "بايتات"
متغير ك: نص = بايتات_من_عدد(٧، ٢، "كبير") + بايتات_من_عدد(٢، ٢، "كبير")
اطبع(عدد_من_بايتات(ك، ٢، ٢، "كبير"))'
expect_ok "bytes keep NUL bytes through file round trip" "٦
٠
٠
٢١٦
٥" 'استورد "بايتات"
استورد "بي_دي_إف"
استورد "ملفات"
متغير ك: نص = بايتات_من_عدد(٠، ٢، "كبير") + "أ" + بايتات_من_عدد(٥، ٢، "صغير")
كتابة_ملف("'"$TMP"'/بايتات.bin"، ك)
متغير ق: نص = قراءة_ملف("'"$TMP"'/بايتات.bin")
اطبع(طول_بايتات(ق))
اطبع(بايت_عند(ق، ٠))
اطبع(بايت_عند(ق، ١))
اطبع(بايت_عند(ق، ٢))
اطبع(عدد_من_بايتات(ق، ٤، ٢، "صغير"))'
expect_ok "bytes float32 layout" "٦٣
١٩٢
٠
٠" 'استورد "بايتات"
استورد "بي_دي_إف"
متغير ف: نص = بايتات_من_عشري(١٫٥، ٤، "كبير")
اطبع(بايت_عند(ف، ٠))
اطبع(بايت_عند(ف، ١))
اطبع(بايت_عند(ف، ٢))
اطبع(بايت_عند(ف، ٣))'
expect_ok "bytes float round trips" "١٫٥
٢٫٢٥
-٠٫٧٥" 'استورد "بايتات"
اطبع(عشري_من_بايتات(بايتات_من_عشري(١٫٥، ٤، "كبير")، ٠، ٤، "كبير"))
اطبع(عشري_من_بايتات(بايتات_من_عشري(٢٫٢٥، ٨، "صغير")، ٠، ٨، "صغير"))
اطبع(عشري_من_بايتات(بايتات_من_عشري(-٠٫٧٥، ٨، "كبير")، ٠، ٨، "كبير"))'
expect_err "bytes reject unknown order" 'استورد "بايتات"
اطبع(بايتات_من_عدد(١، ٤، "متوسط"))' "ترتيب بايتات"
expect_err "bytes reject bad width" 'استورد "بايتات"
اطبع(بايتات_من_عدد(١، ٩، "كبير"))' "عدد بايتات"
expect_err "bytes reject float width 3" 'استورد "بايتات"
اطبع(بايتات_من_عشري(١٫٥، ٣، "كبير"))' "غير مدعوم"
expect_err "bytes reject slice past end" 'استورد "بايتات"
اطبع(عدد_من_بايتات(بايتات_من_عدد(١، ٢، "كبير")، ١، ٤، "كبير"))' "خارج النص"
expect_err "bytes need the import" 'اطبع(بايتات_من_عدد(١، ٤، "كبير"))' "بايتات"

echo "== عمليات البتات =="
expect_ok "bit and" "٨" 'اطبع(١٢ & ١٠)'
expect_ok "bit or" "١٤" 'اطبع(١٢ | ١٠)'
expect_ok "bit xor" "٦" 'اطبع(٥ ^^ ٣)'
expect_ok "bit not" "-٦" 'اطبع(~٥)'
expect_ok "bit not of zero" "-١" 'اطبع(~٠)'
expect_ok "bit not of minus one" "٠" 'اطبع(~-١)'
expect_ok "bit xor of negatives" "-٤" 'اطبع(-٣ ^^ ١)'
expect_ok "bit and binds tighter than xor" "٣" 'اطبع(٢ & ٣ ^^ ١)'
expect_ok "bit xor binds tighter than or" "٦" 'اطبع(١ ^^ ٣ | ٤)'
expect_ok "bit xor parenthesised compares" "صح" 'اطبع((١ ^^ ١) == ٠)'
# الأسبقية: المقارنة أعلى من البتات، فـ١ == ٠ تُقيَّم أولًا فتصير منطقيًا داخل ^^
expect_err "comparison binds tighter than xor" 'اطبع(١ ^^ ١ == ٠)' "صحيحين"
expect_ok "bit xor on any value" "٦" 'متغير س: أي = ٥
اطبع(س ^^ ٣)'
expect_ok "bit not on any value" "-٦" 'متغير س: أي = ٥
اطبع(~س)'
expect_ok "power is still power, not xor" "١٠٢٤" 'اطبع(٢ ^ ١٠)'
expect_ok "shift unchanged" "٨" 'اطبع(١ << ٣)'
expect_err "bit xor rejects decimals" 'اطبع(١٫٥ ^^ ٢)' "صحيحين"
expect_err "bit and rejects text" 'اطبع("أ" & ٢)' "صحيحين"
expect_err "bit not rejects text" 'اطبع(~"أ")' "صحيحًا"

echo "== الرياضيات: ظا_٢ =="
expect_ok "atan2 quadrant 1" "٠٫٧٨٥٣٩٨١٦٣٣٩٧٤٤٨" 'استورد "رياضيات"
اطبع(ظا_٢(١٫٠، ١٫٠))'
expect_ok "atan2 quadrant 2" "٢٫٣٥٦١٩٤٤٩٠١٩٢٣٤" 'استورد "رياضيات"
اطبع(ظا_٢(١٫٠، -١٫٠))'
expect_ok "atan2 quadrant 3" "-٢٫٣٥٦١٩٤٤٩٠١٩٢٣٤" 'استورد "رياضيات"
اطبع(ظا_٢(-١٫٠، -١٫٠))'
expect_ok "atan2 quadrant 4" "-٠٫٧٨٥٣٩٨١٦٣٣٩٧٤٤٨" 'استورد "رياضيات"
اطبع(ظا_٢(-١٫٠، ١٫٠))'
expect_ok "atan2 axes and origin" "٠
١٫٥٧٠٧٩٦٣٢٦٧٩٤٩
٣٫١٤١٥٩٢٦٥٣٥٨٩٧٩
-١٫٥٧٠٧٩٦٣٢٦٧٩٤٩
٠" 'استورد "رياضيات"
اطبع(ظا_٢(٠٫٠، ١٫٠))
اطبع(ظا_٢(١٫٠، ٠٫٠))
اطبع(ظا_٢(٠٫٠، -١٫٠))
اطبع(ظا_٢(-١٫٠، ٠٫٠))
اطبع(ظا_٢(٠٫٠، ٠٫٠))'
expect_ok "atan2 takes ints by widening" "٠٫٧٨٥٣٩٨١٦٣٣٩٧٤٤٨" 'استورد "رياضيات"
اطبع(ظا_٢(١، ١))'
expect_ok "atan2 tells quadrants apart" "خطأ" 'استورد "رياضيات"
اطبع(ظا_٢(١٫٠، ١٫٠) == ظا_٢(-١٫٠، -١٫٠))'
expect_err "atan2 needs numbers" 'استورد "رياضيات"
اطبع(ظا_٢("نص"، ١٫٠))' "خطأ"

echo "== التحويلات =="
expect_ok "convert to text arabic digits" "٤٢" 'اطبع(تحويل_نص(٤٢))'
expect_ok "convert int to text western" "42" 'استورد "نصوص"
اطبع(صحيح_إلى_نص(٤٢))'
expect_ok "convert text to int arabic" "١٢٣" 'استورد "نصوص"
اطبع(نص_إلى_صحيح("١٢٣"))'
expect_ok "convert text to number" "١٫٥" 'استورد "نصوص"
اطبع(نص_إلى_رقم("١٫٥"))'
expect_ok "convert number to text" "1.5" 'استورد "نصوص"
اطبع(رقم_إلى_نص(١٫٥))'
expect_ok "convert int widens to double" "٣٫٥" 'متغير س: عشري = ٣
اطبع(س + 0.5)'
expect_err "convert bad text rejected" 'استورد "نصوص"
اطبع(نص_إلى_صحيح("كلام"))' "ليس عددًا"

echo "== JSON =="
expect_ok "json generate" '{"أ":1,"ب":[2,3]}' 'استورد "بيانات"
اطبع(جيسون_توليد({"أ": ١، "ب": [٢، ٣]}))'
expect_ok "json parse and key" "١" 'استورد "بيانات"
متغير م = جيسون_تحليل("{\"س\": 1}")
اطبع(جيسون_مفتاح(م، "س"))'
expect_ok "json valid" "صح" 'استورد "بيانات"
اطبع(جيسون_سليم("{\"x\": 1}"))'
expect_ok "json invalid" "خطأ" 'استورد "بيانات"
اطبع(جيسون_سليم("{خطأ"))'
expect_ok "json len" "٢" 'استورد "بيانات"
اطبع(جيسون_طول(جيسون_تحليل("[1, 2]")))'
expect_ok "json element" "٢" 'استورد "بيانات"
اطبع(جيسون_عنصر(جيسون_تحليل("[1, 2]"), ١))'
expect_ok "json has" "صح" 'استورد "بيانات"
اطبع(جيسون_فيه(جيسون_تحليل("{\"k\": 1}"), "k"))'

echo "== الملفات =="
cat > "$TMP/files.tbn" <<EOF
استورد "ملفات"
استورد "مجموعات"
متغير مسار: نص = "$TMP/ملف.txt"
اطبع(كتابة_ملف(مسار، "أولًا"))
اطبع(إلحاق_ملف(مسار، "ثانيًا"))
اطبع(قراءة_ملف(مسار))
اطبع(وجود_ملف(مسار))
اطبع(طول_قائمة(قائمة_ملفات("$TMP")) > ٠)
اطبع(حذف_ملف(مسار))
اطبع(وجود_ملف(مسار))
EOF
out="$("$TIBYAN" run "$TMP/files.tbn" 2>"$TMP/err")"
if [ "$out" = "صح
صح
أولًاثانيًا
صح
صح
صح
خطأ" ]; then pass "files write append read exists list delete"; else
    fail "files write append read exists list delete" "([$out])"; sed -n '1,3p' "$TMP/err"
fi
expect_err "files missing file error" 'استورد "ملفات"
اطبع(قراءة_ملف("/لا/يوجد/ملف.txt"))' "لا يمكن فتح الملف"

echo "== قراءة ملف بتيار =="
printf 'أول\nثاني\nثالث' > "$TMP/بلا-نهاية.txt"
printf 'أ\nب\n' > "$TMP/بنهاية.txt"
: > "$TMP/فارغ.txt"
printf 'واحد\r\nاثنان\r\n' > "$TMP/crlf.txt"
printf 'أ\n\nب' > "$TMP/فراغ-في-الوسط.txt"
python3 - "$TMP/طويل.txt" <<'PYLONG'
import sys
open(sys.argv[1], "w").write("x" * 200000 + "\n" + "y\n")
PYLONG
python3 - "$TMP/كثير.txt" <<'PYMANY'
import sys
with open(sys.argv[1], "w") as f:
    for i in range(50000):
        f.write("%05d\n" % i)
PYMANY

# نمط القراءة نفسه في كل اختبار: طالما ليس هل_انتهى_ملف
cat > "$TMP/سطر.tbn" <<'PYFN'
دالة اقرأ_الأسطر(المسار: نص) قائمة:
    متغير م: صحيح = فتح_ملف_للقراءة(المسار)
    متغير نتيجة: قائمة = []
    طالما ليس هل_انتهى_ملف(م):
        أضف(نتيجة، اقرأ_سطر_من_ملف(م))
    أغلق_ملف(م)
    الراجع نتيجة
PYFN
run_lines() { # <name> <file> <expected joined by |> <count>
    {
        printf 'استورد "ملفات"\nاستورد "نصوص"\nاستورد "مجموعات"\n'
        cat "$TMP/سطر.tbn"
        printf 'متغير س: قائمة = اقرأ_الأسطر("%s")\n' "$2"
        printf 'اطبع(طول_قائمة(س))\nاطبع(دمج_قائمة(س، "|"))\n'
    } > "$TMP/سطر-تشغيل.tbn"
    out="$("$TIBYAN" run "$TMP/سطر-تشغيل.tbn" 2>"$TMP/err")"
    want="$(printf '%s\n%s' "$4" "$3")"
    if [ "$out" = "$want" ]; then pass "stream $1"; else
        fail "stream $1" "(out=[$out] want=[$want])"; sed -n '1,3p' "$TMP/err"
    fi
}
run_lines "no trailing newline" "$TMP/بلا-نهاية.txt" "أول|ثاني|ثالث" "٣"
run_lines "trailing newline" "$TMP/بنهاية.txt" "أ|ب" "٢"
run_lines "empty file" "$TMP/فارغ.txt" "" "٠"
run_lines "crlf stripped" "$TMP/crlf.txt" "واحد|اثنان" "٢"
run_lines "empty line kept" "$TMP/فراغ-في-الوسط.txt" "أ||ب" "٣"
run_lines "fifty thousand lines" "$TMP/كثير.txt" "$(python3 -c "
print('|'.join('%05d' % i for i in range(50000)))")" "٥٠٠٠٠"

cat > "$TMP/طويل-تشغيل.tbn" <<EOF
استورد "ملفات"
استورد "نصوص"
متغير م: صحيح = فتح_ملف_للقراءة("$TMP/طويل.txt")
متغير ط: نص = اقرأ_سطر_من_ملف(م)
اطبع(طول_نص(ط))
اطبع(طول_نص(اقرأ_سطر_من_ملف(م)))
اطبع(هل_انتهى_ملف(م))
أغلق_ملف(م)
EOF
out="$("$TIBYAN" run "$TMP/طويل-تشغيل.tbn" 2>"$TMP/err")"
if [ "$out" = "٢٠٠٠٠٠
١
صح" ]; then pass "stream line longer than the buffer"; else
    fail "stream line longer than the buffer" "([$out])"; sed -n '1,3p' "$TMP/err"
fi

expect_err "stream open missing file" 'استورد "ملفات"
فتح_ملف_للقراءة("/tmp/لا-يوجد-هذا-الملف.txt")' "لا يمكن فتح الملف"
expect_err "stream read after close" 'استورد "ملفات"
متغير م: صحيح = فتح_ملف_للقراءة("'"$TMP"'/بنهاية.txt")
أغلق_ملف(م)
اطبع(اقرأ_سطر_من_ملف(م))' "مقبض ملف غير صالح"
expect_err "stream close twice" 'استورد "ملفات"
متغير م: صحيح = فتح_ملف_للقراءة("'"$TMP"'/بنهاية.txt")
أغلق_ملف(م)
أغلق_ملف(م)' "مقبض ملف غير صالح"

echo "== قاعدة بيانات SQLite =="
cat > "$TMP/db.tbn" <<EOF
استورد "قاعدة"
استورد "بيانات"
استورد "ملفات"
استورد "مجموعات"
متغير مسار: نص = "$TMP/طلاب.db"
حذف_ملف(مسار)
متغير ق: صحيح = افتح_قاعدة(مسار)
اطبع(ق > ٠)
أنشئ_جدول(ق، "طلاب"، {"الاسم": "نص"، "العمر": "صحيح"})
أضف_صف(ق، "طلاب"، {"الاسم": "سارة"، "العمر": ٢٢})
أضف_صف(ق، "طلاب"، {"الاسم": "محمد"، "العمر": ٢٦})
اطبع(عدد_التغييرات(ق))
اطبع(آخر_معرّف(ق))
لكل ص في استعلم(ق، "SELECT الاسم FROM طلاب ORDER BY العمر"):
    اطبع(قيمة_قاموس(ص، "الاسم"))
متغير س: أي = صف_واحد_بقيم(ق، "SELECT العمر FROM طلاب WHERE الاسم = ?"، ["محمد"])
اطبع(جيسون_مفتاح(س، "العمر"))
اطبع(طول_قائمة(استعلم_بقيم(ق، "SELECT * FROM طلاب WHERE الاسم = ?"، ["سارة' OR '1'='1"])))
اطبع(طول_نص(إصدار_القاعدة()) > ٠)
اطبع(أغلق_قاعدة(ق))
EOF
out="$("$TIBYAN" run "$TMP/db.tbn" 2>"$TMP/err")"
if [ "$out" = "صح
١
٢
سارة
محمد
٢٦
٠
صح
صح" ]; then pass "db open create insert query bind row lastid changes close"; else
    fail "db open create insert query bind row lastid changes close" "([$out])"; sed -n '1,4p' "$TMP/err"
fi
expect_ok "db sqlite version" "صح" 'استورد "قاعدة"
اطبع(طول_نص(إصدار_القاعدة()) > ٠)'

echo "== الخيوط =="
cat > "$TMP/th.tbn" <<'EOF'
استورد "خيوط"
استورد "مجموعات"
ثابت القناة: صحيح = قناة()
دالة عامل١():
    أرسل_لقناة(القناة، "أ")
دالة عامل٢():
    أرسل_لقناة(القناة، "ب")
متغير خ١: صحيح = شغّل_خيط("عامل١")
متغير خ٢: صحيح = شغّل_خيط("عامل٢")
متغير رسائل: قائمة = [استقبل_من_قناة(القناة)، استقبل_من_قناة(القناة)]
اطبع(دمج_قائمة(فرز_قائمة(رسائل)، ""))
اطبع(انتظر_خيط(خ١))
اطبع(انتظر_خيط(خ٢))
أغلق_قناة(القناة)
EOF
out="$("$TIBYAN" run "$TMP/th.tbn" 2>"$TMP/err")"
if [ "$out" = "أب
صح
صح" ]; then pass "threads two workers channel join"; else
    fail "threads two workers channel join" "([$out])"; sed -n '1,4p' "$TMP/err"
fi
expect_ok "threads cores" "صح" 'استورد "خيوط"
اطبع(عدد_الأنوية() > ٠)'

echo "== ضغط Flate (بي_دي_إف) =="
python3 - "$TMP/مضغوط.bin" <<'PY'
import sys, zlib
data = "نص عربي مضغوط بالفلِيت لاختبار فكّ الضغط.".encode("utf-8")
open(sys.argv[1], "wb").write(zlib.compress(data))
PY
cat > "$TMP/flate.tbn" <<EOF
استورد "بي_دي_إف"
استورد "ملفات"
متغير خام: نص = قراءة_ملف("$TMP/مضغوط.bin")
اطبع(فكّ(خام))
EOF
out="$("$TIBYAN" run "$TMP/flate.tbn" 2>"$TMP/err")"
if [ "$out" = "نص عربي مضغوط بالفلِيت لاختبار فكّ الضغط." ]; then pass "flate decode real zlib stream"; else
    fail "flate decode real zlib stream" "([$out])"; sed -n '1,4p' "$TMP/err"
fi
expect_err "flate decode rejects garbage" 'استورد "بي_دي_إف"
اطبع(فكّ("ليس ضغطًا"))' "خطأ"

echo "== قارئ PNG (صور) =="
python3 - "$TMP" <<'QZMAKE'
import sys, zlib, struct
d = sys.argv[1]
def chunk(typ, data):
    return struct.pack(">I", len(data)) + typ + data + struct.pack(">I", zlib.crc32(typ+data) & 0xffffffff)
def paeth(a, b, c):
    p = a + b - c; pa = abs(p-a); pb = abs(p-b); pc = abs(p-c)
    return a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
def png(path, w, h, ctype, pixels, depth=8, interlace=0, filt=0):
    ch = {0:1, 2:3, 4:2, 6:4}[ctype]
    rb = w * ch
    raw = b""
    prev = bytes(rb)
    for y in range(h):
        row = bytes(pixels[y*rb:(y+1)*rb])
        f = filt if isinstance(filt, int) else filt(y)
        out = bytearray(rb)
        for x in range(rb):
            a = row[x-ch] if x >= ch else 0
            b = prev[x]
            c = prev[x-ch] if x >= ch else 0
            if f == 0: out[x] = row[x]
            elif f == 1: out[x] = (row[x] - a) & 0xff
            elif f == 2: out[x] = (row[x] - b) & 0xff
            elif f == 3: out[x] = (row[x] - ((a + b) >> 1)) & 0xff
            elif f == 4: out[x] = (row[x] - paeth(a, b, c)) & 0xff
        raw += bytes([f]) + bytes(out)
        prev = row
    ihdr = struct.pack(">IIBBBBB", w, h, depth, ctype, 0, 0, interlace)
    open(path, "wb").write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))
png(d + "/rgb.png", 2, 2, 2, [255,0,0, 0,255,0, 0,0,255, 255,255,255])
png(d + "/rgba.png", 2, 1, 6, [255,0,0,128, 0,255,0,255])
png(d + "/gray.png", 2, 1, 0, [10, 200])
png(d + "/deep.png", 1, 1, 2, [0,0,0,0,0,0], depth=16)
png(d + "/inter.png", 1, 1, 2, [1,2,3], interlace=1)
for ft in range(5):
    png(d + "/f%d.png" % ft, 4, 1, 2, [10,20,30, 40,50,60, 70,80,90, 100,110,120], filt=ft)
px = []
for y in range(3):
    for x in range(3):
        px += [x*40+y, 255-x*30, y*50, 200-y*20]
png(d + "/mixed.png", 3, 3, 6, px, filt=lambda y: y % 5)
open(d + "/notpng.png", "wb").write(b"hello world")
QZMAKE

expect_ok "png rgb size and pixels" "٢
٢
٣
١٢
٢٥٥
٢٥٥
٢٥٥" 'استورد "صور"
استورد "بي_دي_إف"
متغير ص: قاموس = فك_png("'"$TMP"'/rgb.png")
اطبع(ص["العرض"])
اطبع(ص["الارتفاع"])
اطبع(ص["القنوات"])
اطبع(طول_بايتات(ص["البكسلات"]))
اطبع(بايت_عند(ص["البكسلات"]، ٠))
اطبع(بايت_عند(ص["البكسلات"]، ٤))
اطبع(بايت_عند(ص["البكسلات"]، ١١))'
expect_ok "png rgba keeps alpha" "٤
١٢٨
٢٥٥" 'استورد "صور"
استورد "بي_دي_إف"
متغير ص: قاموس = فك_png("'"$TMP"'/rgba.png")
اطبع(ص["القنوات"])
اطبع(بايت_عند(ص["البكسلات"]، ٣))
اطبع(بايت_عند(ص["البكسلات"]، ٧))'
expect_ok "png all five filters decode alike" "٥
10،20،30،40،50،60،70،80،90،100،110،120،" 'استورد "نصوص"
استورد "صور"
استورد "بي_دي_إف"
متغير ن: صحيح = ٠
متغير أول: نص = ""
متغير متساوٍ: منطقي = صح
طالما ن < ٥:
    متغير ص: قاموس = فك_png("'"$TMP"'/f" + صحيح_إلى_نص(ن) + ".png")
    متغير ب: نص = ص["البكسلات"]
    متغير س: نص = ""
    متغير ك: صحيح = ٠
    طالما ك < طول_بايتات(ب):
        س = س + صحيح_إلى_نص(بايت_عند(ب، ك)) + "،"
        ك = ك + ١
    لو ن == ٠:
        أول = س
    وإلا لو س != أول:
        متساوٍ = خطأ
    ن = ن + ١
اطبع(ن)
لو متساوٍ:
    اطبع(أول)
وإلا:
    اطبع("مختلف")'
expect_ok "png mixed filters rgba pixels" "0،255،0،200،40،225،0،200،80،195،0،200،1،255،50،180،41،225،50،180،81،195،50،180،2،255،100،160،42،225،100،160،82،195،100،160،" 'استورد "نصوص"
استورد "صور"
استورد "بي_دي_إف"
متغير ص: قاموس = فك_png("'"$TMP"'/mixed.png")
متغير ب: نص = ص["البكسلات"]
متغير س: نص = ""
متغير ك: صحيح = ٠
طالما ك < طول_بايتات(ب):
    س = س + صحيح_إلى_نص(بايت_عند(ب، ك)) + "،"
    ك = ك + ١
اطبع(س)'
expect_ok "png decodes what the graphics library writes" "٤
٣
٣
٣٦
٠
٠
٧" 'استورد "صور"
استورد "رسوميات"
استورد "بي_دي_إف"
رسم_جديد(٤، ٣)
رسم_مستطيل(٠، ٠، ٣، ٢، ٧)
حفظ_رسم("'"$TMP"'/رسم.png")
متغير ص: قاموس = فك_png("'"$TMP"'/رسم.png")
اطبع(ص["العرض"])
اطبع(ص["الارتفاع"])
اطبع(ص["القنوات"])
اطبع(طول_بايتات(ص["البكسلات"]))
اطبع(بايت_عند(ص["البكسلات"]، ٠))
اطبع(بايت_عند(ص["البكسلات"]، ١))
اطبع(بايت_عند(ص["البكسلات"]، ٢))'
expect_err "png rejects grayscale" 'استورد "صور"
فك_png("'"$TMP"'/gray.png")' "نوع ألوان PNG غير مدعوم"
expect_err "png rejects 16 bit" 'استورد "صور"
فك_png("'"$TMP"'/deep.png")' "عمق بتات PNG غير مدعوم"
expect_err "png rejects interlaced" 'استورد "صور"
فك_png("'"$TMP"'/inter.png")' "المتشابك غير مدعوم"
expect_err "png rejects non png file" 'استورد "صور"
فك_png("'"$TMP"'/notpng.png")' "ليس PNG"
expect_err "png rejects missing file" 'استورد "صور"
فك_png("/tmp/لا-توجد-صورة.png")' "لا يمكن فتح ملف الصورة"
expect_err "png needs the import" 'فك_png("'"$TMP"'/rgb.png")' "صور"

echo "== كاتب PNG =="
cat > "$TMP/png.tbn" <<EOF
استورد "رسوميات"
رسم_جديد(٨، ٨)
رسم_مستطيل(٠، ٠، ٧، ٧، ١)
اطبع(حفظ_رسم("$TMP/صورة.png"))
اطبع(حفظ_رسم("$TMP/صورة.ppm"))
EOF
out="$("$TIBYAN" run "$TMP/png.tbn" 2>"$TMP/err")"
if [ "$out" = "صح
صح" ]; then pass "png and ppm written"; else
    fail "png and ppm written" "([$out])"; sed -n '1,3p' "$TMP/err"
fi
if python3 - "$TMP/صورة.png" "$TMP/صورة.ppm" <<'PY'
import sys, zlib, struct
d = open(sys.argv[1], "rb").read()
assert d[:8] == b"\x89PNG\r\n\x1a\n", "bad signature"
i = 8; idat = b""; seen = []
while i < len(d):
    ln = struct.unpack(">I", d[i:i+4])[0]
    typ = d[i+4:i+8]; data = d[i+8:i+8+ln]
    crc = struct.unpack(">I", d[i+8+ln:i+12+ln])[0]
    assert zlib.crc32(typ+data) & 0xffffffff == crc, "bad crc " + typ.decode()
    seen.append(typ)
    if typ == b"IDAT": idat += data
    i += 12 + ln
assert seen[0] == b"IHDR" and seen[-1] == b"IEND", seen
raw = zlib.decompress(idat)
assert len(raw) == 8 * (1 + 8 * 3), len(raw)
assert open(sys.argv[2], "rb").read(11) == b"P6\n8 8\n255\n"
PY
then pass "png structure valid (crc, IHDR/IDAT/IEND, zlib, ppm header)"; else
    fail "png structure valid (crc, IHDR/IDAT/IEND, zlib, ppm header)" ""
fi

echo "== أخطاء الترجمة التعليمية (حماية من الرجوع) =="
expect_err "stdlib call without import names its unit" 'متغير س = ٤
اطبع(صحيح_إلى_نص(س))' "قياسية في وحدة «نصوص»"
expect_err "stdlib call suggests استورد وقت" 'نوم_وقت(٥)' "قياسية في وحدة «وقت»"
expect_err "near-miss suggests closest stdlib name" 'اطبع(اقرأ_ملف("x"))' "هل تقصد «قراءة_ملف»"
expect_err "unknown function keeps plain message" 'اطبع(مجهولة(١))' "دالة غير معرّفة"
expect_err "user function typo suggests local name" 'دالة جمع_عددين(أ: صحيح) صحيح:
    الراجع أ
اطبع(جمع_عدين(١))' "هل تقصد «جمع_عددين»"
# خطأ الأدوات (مترجم C غائب) لا يُنسب إلى سطر في ملف المصدر
printf '%s\n' 'اطبع("ok")' > "$TMP/بناء.tbn"
"$TIBYAN" build "$TMP/بناء.tbn" -o "$TMP/بناء.exe" --target windows >/dev/null 2>"$TMP/err"
if command -v zig >/dev/null 2>&1 || command -v x86_64-w64-mingw32-gcc >/dev/null 2>&1; then
    pass "windows build error has no fake line number (toolchain present, skipped)"
elif grep -q "السطر" "$TMP/err"; then
    fail "windows build error has no fake line number" "([$(sed -n 1p "$TMP/err")])"
else
    pass "windows build error has no fake line number"
fi

echo "== عمق التداخل: لا انهيار صامت =="
for n in 1 64 65 70 127; do
    python3 -c "
n=$n
lines=[' '*(4*i)+'لو صح:' for i in range(n)]
lines.append(' '*(4*n)+'اعرض \"عمق\"')
open('$TMP/nest$n.tbn','w').write('\n'.join(lines)+'\n')"
    expect_rc "nesting depth $n runs" 0 "$TMP/nest$n.tbn"
done
for n in 128 200; do
    python3 -c "
n=$n
lines=[' '*(4*i)+'لو صح:' for i in range(n)]
lines.append(' '*(4*n)+'اعرض \"عمق\"')
open('$TMP/nest$n.tbn','w').write('\n'.join(lines)+'\n')"
    expect_rc "nesting depth $n rejected cleanly" 1 "$TMP/nest$n.tbn"
    if grep -q "مسافة بادئة عميقة" "$TMP/err"; then pass "nesting depth $n explains itself"; else
        fail "nesting depth $n explains itself" "([$(sed -n 1p "$TMP/err")])"
    fi
done
python3 -c "
lines=[' '*(4*i)+'بينما خطأ:' for i in range(70)]
lines.append(' '*(4*70)+'اعرض \"لا\"')
open('$TMP/loop70.tbn','w').write('\n'.join(lines)+'\n')"
expect_rc "nested loops depth 70 run" 0 "$TMP/loop70.tbn"

# --emit-c لا يترك ملف C مقطوعًا عند فشل الترجمة
rm -f "$TMP/مقطوع.c" "$TMP/مقطوع.c.part"
"$TIBYAN" build "$TMP/nest128.tbn" -o "$TMP/مقطوع" --emit-c "$TMP/مقطوع.c" >/dev/null 2>&1
if [ ! -e "$TMP/مقطوع.c" ] && [ ! -e "$TMP/مقطوع.c.part" ]; then
    pass "emit-c leaves no partial C on failure"
else
    fail "emit-c leaves no partial C on failure" ""
fi
printf '%s\n' 'اعرض "مرحبا"' > "$TMP/سليم.tbn"
"$TIBYAN" build "$TMP/سليم.tbn" -o "$TMP/سليم" --emit-c "$TMP/سليم.c" >/dev/null 2>&1
if [ -s "$TMP/سليم.c" ] && grep -q "Generated by Tibyan" "$TMP/سليم.c" && [ ! -e "$TMP/سليم.c.part" ]; then
    pass "emit-c writes complete C on success"
else
    fail "emit-c writes complete C on success" ""
fi

echo "== وسائط البرنامج في run =="
# كل ما بعد اسم الملف يذهب للبرنامج (وسائط() من نظام)، و-- يعيد بقية السطر
# لخيارات المترجم، و-- قبل اسم الملف يُنهي الخيارات. هذه كانت عيبًا: run
# كان يرفض أول وسيط للبرنامج كأنه خيار للمترجم.
cat > "$TMP/وسائط.tbn" <<'EOF'
استورد "نظام"
استورد "مجموعات"
متغير ق = وسائط()
اعرض(طول_قائمة(ق))
لكل ع في ق:
    اعرض(ع)
EOF
run_echo() { # run_echo <name> <expected> <args...>
    name="$1"; want="$2"; shift 2
    out="$("$TIBYAN" run "$@" 2>"$TMP/err")"
    if [ "$out" = "$want" ]; then pass "$name"; else
        fail "$name" "(out=[$out] wanted=[$want])"; sed -n '1,2p' "$TMP/err"
    fi
}
run_echo "run passes args after the file" "٢
7
مرحبا" "$TMP/وسائط.tbn" 7 مرحبا
run_echo "run passes option-like args to the program" "٢
-v
--flag" "$TMP/وسائط.tbn" -v --flag
run_echo "run takes compiler options before the file" "١
a" --cc cc "$TMP/وسائط.tbn" a
run_echo "run -- after the file returns to compiler options" "١
x" "$TMP/وسائط.tbn" x -- --cc cc
run_echo "run -- before the file ends options" "١
-q" -- "$TMP/وسائط.tbn" -q
run_echo "run without args passes none" "٠" "$TMP/وسائط.tbn"
"$TIBYAN" run --nope "$TMP/وسائط.tbn" >/dev/null 2>"$TMP/err"
if grep -q "خيار غير معروف" "$TMP/err" && grep -q "وسائط البرنامج" "$TMP/err"; then
    pass "run names the bad compiler option and where program args go"
else
    fail "run names the bad compiler option" "([$(sed -n 1p "$TMP/err")])"
fi

echo "== check يقبل ما يقبله run =="
# عيب: run يقبل الفاصلة اللاتينية واعرض(س)، وcheck كان يرفضهما. الآن check
# بوابة صحة لا شكل، وبوابة الشكل fmt --check وحدها.
printf '%s\n' 'دالة جمع(أ: صحيح، ب: صحيح) صحيح:' '    الراجع أ + ب' 'اعرض(جمع(1, 2))' > "$TMP/لين.tbn"
out="$("$TIBYAN" run "$TMP/لين.tbn" 2>"$TMP/err")"
if [ "$out" = "٣" ]; then pass "run accepts latin comma and parens"; else
    fail "run accepts latin comma and parens" "([$out])"
fi
"$TIBYAN" check "$TMP/لين.tbn" >"$TMP/out" 2>"$TMP/err"
if [ $? -eq 0 ] && grep -q "سليم" "$TMP/out"; then
    pass "check accepts what run accepts (latin comma, parens)"
else
    fail "check accepts what run accepts" "(rc=$? out=[$(cat "$TMP/out")])"; sed -n '1,2p' "$TMP/err"
fi
if grep -q "تنبيه تنسيق" "$TMP/err"; then
    pass "check still reports formatting as a non-fatal note"
else
    fail "check still reports formatting as a non-fatal note" "([$(sed -n 1p "$TMP/err")])"
fi
if "$TIBYAN" fmt "$TMP/لين.tbn" --check >/dev/null 2>&1; then
    fail "fmt --check stays the formatting gate" "(unexpectedly clean)"
else
    pass "fmt --check stays the formatting gate"
fi
printf '%s\n' 'متغير س: صحيح = "نص"' > "$TMP/خطأ_نوع.tbn"
if "$TIBYAN" check "$TMP/خطأ_نوع.tbn" >/dev/null 2>"$TMP/err"; then
    fail "check still fails on a type error" "(exit 0)"
elif grep -q "لا يناسب" "$TMP/err"; then
    pass "check still fails on a type error"
else
    fail "check still fails on a type error" "([$(sed -n 1p "$TMP/err")])"
fi

echo "== رسالة اسم التعداد كنوع =="
printf '%s\n' 'خيارات فصل:' '    صيف' '    شتاء' 'متغير ف: فصل = صيف' > "$TMP/تعداد_كنوع.tbn"
"$TIBYAN" run "$TMP/تعداد_كنوع.tbn" >/dev/null 2>"$TMP/err"
if grep -q "اسم تعداد لا نوع" "$TMP/err" && grep -q "«فصل»" "$TMP/err"; then
    pass "enum name as type says it is an enum, and names it"
else
    fail "enum name as type says it is an enum" "([$(sed -n 1p "$TMP/err")])"
fi
printf '%s\n' 'خيارات فصل:' '    صيف' 'ثابت ف: فصل = صيف' > "$TMP/تعداد_ثابت.tbn"
"$TIBYAN" run "$TMP/تعداد_ثابت.tbn" >/dev/null 2>"$TMP/err"
if grep -q "«فصل» اسم تعداد لا نوع" "$TMP/err"; then
    pass "enum name as const type says it is an enum"
else
    fail "enum name as const type says it is an enum" "([$(sed -n 1p "$TMP/err")])"
fi
printf '%s\n' 'متغير ف: لا_يوجد = ١' 'اعرض(ف)' > "$TMP/نوع_مجهول.tbn"
"$TIBYAN" run "$TMP/نوع_مجهول.tbn" >/dev/null 2>"$TMP/err"
if grep -q "النوع غير معرّف: لا_يوجد" "$TMP/err"; then
    pass "unknown type name is reported as an undefined type, named"
else
    fail "unknown type name is reported as undefined" "([$(sed -n 1p "$TMP/err")])"
fi

echo "== حد_عمق_النداء: المعامل إلزامي والتوثيق يطابق الواقع =="
printf '%s\n' 'اعرض(حد_عمق_النداء())' > "$TMP/عمق0.tbn"
"$TIBYAN" run "$TMP/عمق0.tbn" >/dev/null 2>"$TMP/err"
if grep -q "تتوقع 1 معاملًا" "$TMP/err"; then
    pass "حد_عمق_النداء without an argument is rejected"
else
    fail "حد_عمق_النداء without an argument is rejected" "([$(sed -n 1p "$TMP/err")])"
fi
printf '%s\n' 'اعرض(حد_عمق_النداء(٥٠٠٠))' > "$TMP/عمق1.tbn"
out="$("$TIBYAN" run "$TMP/عمق1.tbn" 2>"$TMP/err")"
if [ "$out" = "٢٠٤٨" ]; then pass "حد_عمق_النداء returns the previous limit"; else
    fail "حد_عمق_النداء returns the previous limit" "([$out])"
fi
if grep -q "المعامل إلزامي" "$REPO/دليل/الأساسيات.md" &&    ! grep -q "وبدون معامل يُرجع القيمة الحالية" "$REPO/دليل/الأساسيات.md"; then
    pass "دليل/الأساسيات.md matches the real behaviour of حد_عمق_النداء"
else
    fail "دليل/الأساسيات.md matches the real behaviour of حد_عمق_النداء" ""
fi

echo "== install.sh من مسار ==="
if [ -f "$REPO/install.sh" ]; then
    rm -rf "$TMP/prefix"
    if ( cd "$TMP" && TIBYAN_PREFIX="$TMP/prefix" sh "$REPO/install.sh" >/dev/null 2>&1 ) &&
       [ -x "$TMP/prefix/bin/tibyan" ]; then
        pass "install.sh works from its own path outside the tree"
    else
        fail "install.sh works from its own path outside the tree" ""
    fi
fi

echo "== أدوات سطر الأوامر =="
printf '%s\n' 'اطبع ٤٢' > "$TMP/عد.tbn"
n=$("$TIBYAN" bench "$TMP/عد.tbn" ٣ 2>/dev/null | grep -c '٤٢')
if [ "$n" = "3" ]; then pass "bench accepts arabic digit count"; else
    fail "bench accepts arabic digit count" "(ran $n times)"
fi
n=$("$TIBYAN" bench "$TMP/عد.tbn" 3 2>/dev/null | grep -c '٤٢')
if [ "$n" = "3" ]; then pass "bench accepts western digit count"; else
    fail "bench accepts western digit count" "(ran $n times)"
fi
if "$TIBYAN" check "$TMP/عد.tbn" >/dev/null 2>&1 && "$TIBYAN" fmt "$TMP/عد.tbn" --check >/dev/null 2>&1; then
    pass "check and fmt agree on canonical source"
else
    fail "check and fmt agree on canonical source" ""
fi

echo "== حزم المثال في examples/packages-src =="
if [ -d "$REPO/examples/packages-src/حسابيات" ] && [ -d "$REPO/examples/packages-src/نصيات" ]; then
    mkdir -p "$TMP/pk/مكتبات"
    cp -r "$REPO/examples/packages-src/حسابيات" "$TMP/pk/مكتبات/"
    cp -r "$REPO/examples/packages-src/نصيات" "$TMP/pk/مكتبات/"
    cat > "$TMP/pk/u.tbn" <<'EOF'
اجلب "حسابيات"
اجلب "نصيات"
اطبع(مربع(٧))
اطبع(تحية("سارة"))
EOF
    out="$( cd "$TMP/pk" && "$TIBYAN_ABS" run u.tbn 2>"$TMP/err" )"
    if [ "$out" = "٤٩
أهلًا سارة" ]; then pass "example packages import and run"; else
        fail "example packages import and run" "([$out])"; sed -n '1,3p' "$TMP/err"
    fi
fi

echo "== حراسة الانفجار والمدخلات الغريبة =="
python3 -c "print('اعرض ' + '+'.join(['1']*40000))" > "$TMP/حد٤٠.tbn"
expect_rc "40000-term sum rejected cleanly" 1 "$TMP/حد٤٠.tbn"
if grep -q "عملية متتالية" "$TMP/err"; then pass "40000-term sum explains itself"; else
    fail "40000-term sum explains itself" "([$(sed -n 1p "$TMP/err")])"
fi
python3 -c "print('اعرض ' + '+'.join(['1']*100000))" > "$TMP/حد١٠٠.tbn"
expect_rc "100000-term sum rejected cleanly" 1 "$TMP/حد١٠٠.tbn"
python3 -c "print('اعرض ' + '+'.join(['1']*10000))" > "$TMP/حد١٠.tbn"
expect_rc "10000-term sum still runs" 0 "$TMP/حد١٠.tbn"

mkdir -p "$TMP/مجلد"
expect_rc "run on a directory is an error" 1 "$TMP/مجلد"
if grep -q "مجلد لا ملف" "$TMP/err"; then pass "directory error is clear"; else
    fail "directory error is clear" "([$(sed -n 1p "$TMP/err")])"
fi
ln -sfn "$TMP/مجلد" "$TMP/رابط" 2>/dev/null
expect_rc "run on a symlink to a directory is an error" 1 "$TMP/رابط"

printf 'اعرض "أ"\000اعرض "ب"\n' > "$TMP/صفر.tbn"
expect_rc "NUL byte in source is an error" 1 "$TMP/صفر.tbn"
if grep -q "بايت صفر" "$TMP/err"; then pass "NUL error is clear"; else
    fail "NUL error is clear" "([$(sed -n 1p "$TMP/err")])"
fi

printf "%s\n" "اعرض 'مرحبا'" > "$TMP/مفرد.tbn"
out="$("$TIBYAN" run "$TMP/مفرد.tbn" 2>&1)"; rc=$?
if [ $rc -eq 0 ] && [ "$out" = "مرحبا" ]; then pass "single-quoted string runs"; else
    fail "single-quoted string runs" "([$out])"
fi
if "$TIBYAN" fmt "$TMP/مفرد.tbn" --check >/dev/null 2>&1; then
    pass "fmt accepts single-quoted string"
else
    fail "fmt accepts single-quoted string" ""
fi
"$TIBYAN" fmt "$TMP/مفرد.tbn" >/dev/null 2>&1
if [ "$(cat "$TMP/مفرد.tbn")" = "اعرض 'مرحبا'" ] && "$TIBYAN" fmt "$TMP/مفرد.tbn" --check >/dev/null 2>&1; then
    pass "fmt keeps single quotes idempotent"
else
    fail "fmt keeps single quotes idempotent" "([$(cat "$TMP/مفرد.tbn")])"
fi

expect_err "shift by 64 is a runtime error" 'اطبع(١ << ٦٤)' "خارج النطاق"
expect_err "negative shift is a runtime error" 'اطبع(١ << -١)' "خارج النطاق"
expect_ok "shift in range still works" "٨" 'اطبع(١ << ٣)'

# فشل مترجم C يعرض سببه، وغيابه يقال صراحةً
printf '%s\n' 'اطبع ١' > "$TMP/بناء٢.tbn"
TIBYAN_CC="cc -Wl,--no-such-flag-xyz" "$TIBYAN" build "$TMP/بناء٢.tbn" -o "$TMP/بناء٢" >/dev/null 2>"$TMP/err"
if grep -q "ما قاله مترجم C" "$TMP/err" && grep -q "unrecognized option" "$TMP/err"; then
    pass "compiler failure shows its own stderr"
else
    fail "compiler failure shows its own stderr" "([$(head -2 "$TMP/err" | tail -1)])"
fi
TIBYAN_CC="مترجم-غير-موجود" "$TIBYAN" build "$TMP/بناء٢.tbn" -o "$TMP/بناء٢" >/dev/null 2>"$TMP/err"
if grep -q "مترجم C غير موجود" "$TMP/err"; then
    pass "missing compiler is named as missing"
else
    fail "missing compiler is named as missing" "([$(sed -n 1p "$TMP/err")])"
fi

echo "---"
echo "passed: $PASS, failed: $FAIL"
[ "$FAIL" -eq 0 ]
