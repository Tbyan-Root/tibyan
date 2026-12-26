#!/bin/sh
# اختبار البلاي جراوند: يبنيه، يشغّله على منفذ محلي، ويتأكد أن التشغيل
# والفحص والتنسيق تعمل وأن رسالة الخطأ تصل كاملة برقم السطر.
TIBYAN="${1:-./tibyan}"
BIN=playground/playground
TMP="$(mktemp -d)"
PORT=8899
PASS=0; FAIL=0
ok(){ PASS=$((PASS+1)); echo "ok - $1"; }
bad(){ FAIL=$((FAIL+1)); echo "FAIL - $1"; }

if [ ! -x "$BIN" ]; then
    bad "playground binary missing (run make playground/$BIN)"; echo "---"; echo "passed: $PASS, failed: $FAIL"; exit 1
fi

"$BIN" --root . --tibyan "$TIBYAN" --port $PORT >"$TMP/log" 2>&1 &
SRV=$!
trap 'kill $SRV 2>/dev/null; rm -rf "$TMP"' EXIT
i=0
while [ $i -lt 40 ]; do
    if curl -s -o /dev/null "http://127.0.0.1:$PORT/" 2>/dev/null; then break; fi
    i=$((i+1)); sleep 0.1
done

code=$(curl -s -o "$TMP/page" -w '%{http_code}' "http://127.0.0.1:$PORT/")
if [ "$code" = "200" ] && grep -q 'بلاي جراوند' "$TMP/page"; then ok "serves the page"; else bad "serves the page [$code]"; fi

out=$(printf 'متغير س: صحيح = ٢٠\nاعرض س + ٢٢\n' | curl -s --data-binary @- "http://127.0.0.1:$PORT/run")
case "$out" in *'"code":0'*'٤٢'*) ok "runs a program";; *) bad "runs a program [$out]";; esac

out=$(printf 'متغير س: صحيح = \n' | curl -s --data-binary @- "http://127.0.0.1:$PORT/run")
case "$out" in *'خطأ في ملف'*'السطر ١'*'الإصلاح'*) ok "shows the compiler error with its line";; *) bad "shows the compiler error [$out]";; esac

out=$(printf 'دالة ف() صحيح:\n      أرجع ٧\n' | curl -s --data-binary @- "http://127.0.0.1:$PORT/fmt")
case "$out" in *'    الراجع ٧'*) ok "formats code";; *) bad "formats code [$out]";; esac

out=$(curl -s "http://127.0.0.1:$PORT/words.json")
if printf '%s' "$out" | grep -q '"keywords"' && \
   printf '%s' "$out" | grep -q 'الراجع' && \
   printf '%s' "$out" | grep -q 'اطبع'; then
    ok "words list generated from the language"
else bad "words list generated from the language"; fi
case "$out" in
    *'"("'*|*'TK_'*) bad "words list has no stray symbols";;
    *) ok "words list has no stray symbols";;
esac

out=$(curl -s "http://127.0.0.1:$PORT/examples")
case "$out" in \[*'basics.tbn'*) ok "lists examples";; *) bad "lists examples";; esac

echo "---"
echo "passed: $PASS, failed: $FAIL"
[ "$FAIL" -eq 0 ]
