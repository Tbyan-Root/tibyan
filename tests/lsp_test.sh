#!/bin/sh
# اختبارات خادم اللغة (tibyan lsp): حوار JSON-RPC 2.0 حقيقي على stdio،
# بلا محرر. يغطي: التهيئة وإعلان القدرات، didOpen مع ملف سليم (بلا
# تشخيصات) وملف فيه أخطاء (رسائل عربية بموضعها وإصلاحها)، إكمال من
# المكتبة القياسية والكلمات والرموز، وثائق عند المرور (دالة الملف ودالة
# قياسية)، رموز المستند، الانتقال للتعريف، التنسيق، didChange التزايدي،
# didClose يمسح التشخيصات، ثم shutdown/exit.
set -u
TIBYAN="${1:-./tibyan}"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
PASS=0; FAIL=0
ok()  { PASS=$((PASS+1)); echo "ok - $1"; }
skip(){ echo "skip - $1"; }
bad() { FAIL=$((FAIL+1)); echo "FAIL - $1"; }

# إطار LSP: ترويسة Content-Length ثم جسم الرسالة كما هو
frame() {
    len=$(wc -c < "$1" | tr -d ' ')
    printf 'Content-Length: %s\r\n\r\n' "$len"
    cat "$1"
}

# has <نمط-grep> <الوصف>: البحث في مخرجات الخادم
has() {
    if grep -qF -- "$1" "$TMP/out.txt"; then ok "$2"; else
        bad "$2"
        printf '  بحثت عن: %s\n' "$1"
    fi
}
hasnt() {
    if grep -qF -- "$1" "$TMP/out.txt"; then
        bad "$2"; printf '  وجدت ما لا يجب: %s\n' "$1"
    else ok "$2"; fi
}

CLEAN="$TMP/سليم.tbn"
cat > "$CLEAN" <<'EOF'
استورد "نصوص"

### يجمع عددين صحيحين.
دالة جمع(أ: صحيح، ب: صحيح) صحيح:
    أعِد أ + ب

المجموع = جمع(٢، ٣)
اعرض المجموع
اعرض طول_نص("س")
EOF

BAD="$TMP/خطأ.tbn"
cat > "$BAD" <<'EOF'
دالة جمع(أ: صحيح، ب: صحيح) صحيح:
    أعِد أ + ب

المجموع = جمع(٢، ٣)
اعرض مجهول
EOF

UGLY="$TMP/قبيح.tbn"
cat > "$UGLY" <<'EOF'
دالة جمع(أ: صحيح، ب: صحيح) صحيح:
    أعِد أ + ب

المجموع=جمع(٢،٣)
EOF

URI_CLEAN="file://$CLEAN"
URI_BAD="file://$BAD"
URI_UGLY="file://$UGLY"

# ---- رسائل الجلسة ----
cat > "$TMP/1.json" <<EOF
{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"processId":null,"rootUri":null,"capabilities":{}}}
EOF
cat > "$TMP/2.json" <<EOF
{"jsonrpc":"2.0","method":"initialized","params":{}}
EOF
cat > "$TMP/3.json" <<EOF
{"jsonrpc":"2.0","method":"textDocument/didOpen","params":{"textDocument":{"uri":"$URI_CLEAN","languageId":"tibyan","version":1,"text":"$(printf '%s' "$(cat "$CLEAN")" | sed 's/\\/\\\\/g; s/"/\\"/g' | tr '\n' '\001')"}}}
EOF
# نحوّل \001 إلى \n في JSON
sed -i 's/\x01/\\n/g' "$TMP/3.json"

cat > "$TMP/4.json" <<EOF
{"jsonrpc":"2.0","method":"textDocument/didOpen","params":{"textDocument":{"uri":"$URI_BAD","languageId":"tibyan","version":1,"text":"$(printf '%s' "$(cat "$BAD")" | sed 's/\\/\\\\/g; s/"/\\"/g' | tr '\n' '\001')"}}}
EOF
sed -i 's/\x01/\\n/g' "$TMP/4.json"

cat > "$TMP/5.json" <<EOF
{"jsonrpc":"2.0","id":2,"method":"textDocument/completion","params":{"textDocument":{"uri":"$URI_CLEAN"},"position":{"line":8,"character":5}}}
EOF
cat > "$TMP/6.json" <<EOF
{"jsonrpc":"2.0","id":3,"method":"textDocument/hover","params":{"textDocument":{"uri":"$URI_CLEAN"},"position":{"line":8,"character":7}}}
EOF
cat > "$TMP/7.json" <<EOF
{"jsonrpc":"2.0","id":4,"method":"textDocument/hover","params":{"textDocument":{"uri":"$URI_CLEAN"},"position":{"line":6,"character":11}}}
EOF
cat > "$TMP/8.json" <<EOF
{"jsonrpc":"2.0","id":5,"method":"textDocument/documentSymbol","params":{"textDocument":{"uri":"$URI_CLEAN"}}}
EOF
cat > "$TMP/9.json" <<EOF
{"jsonrpc":"2.0","id":6,"method":"textDocument/definition","params":{"textDocument":{"uri":"$URI_BAD"},"position":{"line":3,"character":13}}}
EOF
cat > "$TMP/10.json" <<EOF
{"jsonrpc":"2.0","method":"textDocument/didOpen","params":{"textDocument":{"uri":"$URI_UGLY","languageId":"tibyan","version":1,"text":"$(printf '%s' "$(cat "$UGLY")" | sed 's/\\/\\\\/g; s/"/\\"/g' | tr '\n' '\001')"}}}
EOF
sed -i 's/\x01/\\n/g' "$TMP/10.json"
cat > "$TMP/11.json" <<EOF
{"jsonrpc":"2.0","id":7,"method":"textDocument/formatting","params":{"textDocument":{"uri":"$URI_UGLY"},"options":{"tabSize":4,"insertSpaces":true}}}
EOF
cat > "$TMP/12.json" <<EOF
{"jsonrpc":"2.0","method":"textDocument/didChange","params":{"textDocument":{"uri":"$URI_CLEAN","version":2},"contentChanges":[{"range":{"start":{"line":7,"character":0},"end":{"line":7,"character":0}},"text":"اعرض ضائع\n"}]}}
EOF
cat > "$TMP/13.json" <<EOF
{"jsonrpc":"2.0","method":"textDocument/didClose","params":{"textDocument":{"uri":"$URI_BAD"}}}
EOF
cat > "$TMP/14.json" <<EOF
{"jsonrpc":"2.0","id":8,"method":"shutdown"}
EOF
cat > "$TMP/15.json" <<EOF
{"jsonrpc":"2.0","method":"exit"}
EOF

{
    for n in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15; do
        frame "$TMP/$n.json"
    done
} | "$TIBYAN" lsp > "$TMP/out.txt" 2> "$TMP/err.txt"
RC=$?

# ============ ١) التهيئة والقدرات ============
if [ "$RC" -eq 0 ]; then ok "الخادم خرج بصفر بعد exit"; else bad "الخادم خرج بصفر بعد exit (rc=$RC)"; fi
has '"name":"tibyan-lsp"' "initialize يعلن خادم tibyan-lsp"
has '"hoverProvider":true' "القدرات: وثائق عند المرور"
has '"documentSymbolProvider":true' "القدرات: رموز المستند"
has '"definitionProvider":true' "القدرات: الانتقال للتعريف"
has '"documentFormattingProvider":true' "القدرات: التنسيق"
has '"textDocumentSync":{"openClose":true,"change":2' "القدرات: مزامنة تزايدية"

# ============ ٢) الملف السليم: لا تشخيصات ============
if [ "$(grep -c "\"uri\":\"$URI_CLEAN\",\"diagnostics\":\[\]" "$TMP/out.txt")" -ge 1 ]; then
    ok "ملف سليم بلا تشخيصات (والمكتبة القياسية المستوردة لا تُخطئ)"
else
    bad "ملف سليم بلا تشخيصات"
    grep -o '"diagnostics":\[[^]]*\]' "$TMP/out.txt" | head -3
fi

# ============ ٣) التشخيصات: عربية، بموضع، وبإصلاح ============
has 'متغير غير معرّف: مجهول' "تشخيص عربي لمتغير غير معرّف"
has '"range":{"start":{"line":4,"character":5}' "التشخيص يحمل السطر والعمود (مجهول في السطر ٥ عمود ٦)"
has 'الإصلاح: ' "التشخيص يحمل الإصلاح المقترح"
has '"severity":1' "الخطأ بدرجة Error"

# ============ ٤) الإكمال ============
has '"label":"طول_نص"' "الإكمال: دالة من المكتبة القياسية"
has '"label":"دالة"' "الإكمال: كلمة من اللغة"
has '"label":"جمع"' "الإكمال: دالة معرّفة في الملف"
has '"label":"المجموع"' "الإكمال: متغير معرّف في الملف"
has '← صحيح' "الإكمال: تفاصيل نوع الإرجاع"

# ============ ٥) وثائق عند المرور ============
has 'دالة جمع(أ: صحيح، ب: صحيح) صحيح' "hover: توقيع دالة الملف"
has 'يجمع عددين صحيحين' "hover: وصف الدالة من تعليقها"
has 'طول_نص(نص) ← صحيح' "hover: توقيع دالة قياسية"
has 'مكتبة «نصوص»' "hover: مكتبة الدالة القياسية"

# ============ ٦) رموز المستند والانتقال للتعريف ============
has '"name":"جمع","detail":"دالة جمع(أ: صحيح، ب: صحيح) صحيح","kind":12' "documentSymbol: الدالة بنوعها"
if grep -qF "\"result\":{\"uri\":\"$URI_BAD\",\"range\":{\"start\":{\"line\":0,\"character\":5}" "$TMP/out.txt"; then
    ok "definition: يشير إلى سطر تعريف الدالة"
else
    bad "definition: يشير إلى سطر تعريف الدالة"
    grep -o '"result":{"uri":"[^"]*","range":{[^}]*}' "$TMP/out.txt" | head -2
fi

# ============ ٧) التنسيق ============
has 'المجموع = جمع(٢، ٣)' "formatting: يعيد نصًا منسّقًا"
has '"result":[{"range":{"start":{"line":0,"character":0}' "formatting: تعديل يغطي المستند"

# ============ ٨) didChange التزايدي ============
has 'متغير غير معرّف: ضائع' "didChange التزايدي: تشخيص السطر الجديد"

# ============ ٩) didClose يمسح التشخيصات ============
if [ "$(grep -c "\"uri\":\"$URI_BAD\",\"diagnostics\":\[\]" "$TMP/out.txt")" -ge 1 ]; then
    ok "didClose يمسح تشخيصات المستند"
else
    bad "didClose يمسح تشخيصات المستند"
fi

# ============ ١٠) النظافة: stdout بروتوكول فقط، والتشخيص على stderr ============
if [ "$(grep -o 'Content-Length: ' "$TMP/out.txt" | wc -l | tr -d ' ')" -ge 10 ]; then
    ok "كل مخرجات stdout رسائل بإطار Content-Length"
else
    bad "كل مخرجات stdout رسائل بإطار Content-Length"
    head -5 "$TMP/out.txt"
fi
if head -c 20 "$TMP/out.txt" | grep -q '^Content-Length: '; then
    ok "أول بايت في stdout إطار بروتوكول لا كلام"
else
    bad "أول بايت في stdout إطار بروتوكول لا كلام"
    head -c 80 "$TMP/out.txt"
fi
if grep -v 'جاهز على stdio' "$TMP/err.txt" | grep -q .; then
    bad "stderr نظيف من ضجيج المترجم"
    sed -n '1,5p' "$TMP/err.txt"
else
    ok "stderr نظيف من ضجيج المترجم"
fi

# ============ ١١) المترجم المرفق مع إضافة VS Code ============
BUNDLED="editor/vscode/bin/linux-x64/tibyan"
if [ -x "$BUNDLED" ]; then
    if [ "$("$BUNDLED" --version 2>/dev/null)" = "$("$TIBYAN" --version 2>/dev/null)" ]; then
        ok "المترجم المرفق في الإضافة يطابق نسخة المصدر"
    else
        bad "المترجم المرفق في الإضافة يطابق نسخة المصدر (أعد بناءه: انظر editor/vscode/README.md)"
    fi
    # نفس الحوار على الثنائي المرفق نفسه: ما يُشحن في الإضافة يخدم LSP فعلًا
    {
        for n in 1 2 4; do frame "$TMP/$n.json"; done
        frame "$TMP/15.json"
    } | "$BUNDLED" lsp > "$TMP/out2.txt" 2>/dev/null
    if grep -qF 'متغير غير معرّف: مجهول' "$TMP/out2.txt"; then
        ok "الثنائي المرفق نفسه يخدم LSP"
    else
        bad "الثنائي المرفق نفسه يخدم LSP"
    fi
    if [ "$(head -c 2 editor/vscode/bin/win32-x64/tibyan.exe 2>/dev/null)" = "MZ" ]; then
        ok "نسخة ويندوز المرفقة ملف PE سليم"
    else
        bad "نسخة ويندوز المرفقة ملف PE سليم"
    fi
    if [ -s editor/vscode/assets/AGENTS.md ]; then
        ok "نسخة AGENTS.md المرفقة موجودة"
    else
        bad "نسخة AGENTS.md المرفقة موجودة"
    fi
else
    skip "المترجم المرفق مع الإضافة (لا يوجد $BUNDLED)"
fi

echo "---"
echo "passed: $PASS, failed: $FAIL"
[ "$FAIL" -eq 0 ]
