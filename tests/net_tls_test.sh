#!/bin/sh
# اختبارات الشبكة: جلب HTTP كاملًا، فك chunked وgzip، متابعة التحويل، المهلة،
# الرد المشوّه، إبقاء الاتصال، وخادم TLS محلي بشهادة موقّعة ذاتيًا مع POST
# ذهابًا وعودة ورفض شهادة غير موثوقة، وجلب https حقيقي.
# ما يحتاج شبكة خارجية أو OpenSSL يتخطّى برسالة صريحة، فلا يصير الاختبار
# أحمر على جهاز بلا إنترنت أو بلا libssl.
set -u
TIBYAN="${1:-./tibyan}"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
PASS=0; FAIL=0
ok()  { PASS=$((PASS+1)); echo "ok - $1"; }
bad() { FAIL=$((FAIL+1)); echo "FAIL - $1"; }
skip(){ echo "skip - $1"; }

# تشغيل برنامج تبيان؛ الأخطاء إلى ملف واحد نطبعه عند الفشل
run() { "$TIBYAN" run "$1" 2>"$TMP/err"; }
flat() { printf '%s' "$1" | tr '\n' '|'; }

# ---- ما هو متاح على هذا الجهاز ----
HAVE_SSL=0
printf 'int main(void){return 0;}\n' > "$TMP/probe.c"
if cc "$TMP/probe.c" -l:libssl.so.3 -l:libcrypto.so.3 -o "$TMP/probe" 2>/dev/null; then
    HAVE_SSL=1
fi
HAVE_TOOL=0
command -v openssl >/dev/null 2>&1 && HAVE_TOOL=1
HAVE_NET=0
if command -v curl >/dev/null 2>&1 && curl -s -m 10 -o /dev/null https://example.com/ 2>/dev/null; then
    HAVE_NET=1
fi
HAVE_GZIP=0
command -v gzip >/dev/null 2>&1 && HAVE_GZIP=1

# شهادة موقّعة ذاتيًا للاختبار المحلي: هي جذر الثقة نفسه، واسمها 127.0.0.1
if [ "$HAVE_TOOL" = 1 ]; then
    openssl req -x509 -newkey rsa:2048 -nodes \
        -keyout "$TMP/key.pem" -out "$TMP/cert.pem" -days 2 \
        -subj "/CN=localhost" \
        -addext "subjectAltName=IP:127.0.0.1,DNS:localhost" >/dev/null 2>&1
    [ -s "$TMP/cert.pem" ] || HAVE_TOOL=0
fi

# ============ ١) طلب http كامل: الحالة والرؤوس والجسم ============
cat > "$TMP/basic.tbn" <<EOF
استورد "خادم"
استورد "شبكة"
استورد "خيوط"
استورد "نصوص"

ثابت القناة: صحيح = قناة()

دالة خدمة():
    متغير خ: صحيح = ابدأ(٠)
    أرسل_لقناة(القناة، صحيح_إلى_نص(المنفذ(خ)))
    متغير اتصال: صحيح = اقبل(خ)
    متغير ط = اقرأ_طلب(اتصال)
    رد(اتصال، ٢٠١، "text/plain; charset=utf-8"، "المسار " + ط.المسار)
    أغلق(اتصال)

متغير ع = شغل_خيط("خدمة")
متغير الميناء: نص = استقبل_من_قناة(القناة)
متغير ر = جلب("http://127.0.0.1:" + الميناء + "/مرحبا"، "GET"، {}، ""، ٥٠٠٠، خطأ)
اطبع(ر.الحالة)
اطبع(رأس(ر، "Content-Type"))
اطبع(ر.الجسم)
انتظر_خيط(ع)
EOF
out="$(run "$TMP/basic.tbn")"
if [ "$out" = "٢٠١
text/plain; charset=utf-8
المسار /مرحبا" ]; then
    ok "http request returns status, headers and body"
else
    bad "http request returns status, headers and body [$(flat "$out")]"; cat "$TMP/err"
fi

# ============ ٢) فك chunked وgzip معًا ============
if [ "$HAVE_GZIP" = 1 ]; then
    printf 'مرحبا بالعالم من تبيان' | gzip -c > "$TMP/body.gz"
    SZ=$(wc -c < "$TMP/body.gz" | tr -d ' ')
    HEX=$(printf '%x' "$SZ")
    cat > "$TMP/gz.tbn" <<EOF
استورد "خادم"
استورد "شبكة"
استورد "خيوط"
استورد "نصوص"
استورد "ملفات"

ثابت القناة: صحيح = قناة()

دالة خدمة():
    متغير خ: صحيح = ابدأ(٠)
    أرسل_لقناة(القناة، صحيح_إلى_نص(المنفذ(خ)))
    متغير اتصال: صحيح = اقبل(خ)
    اقرأ_طلب(اتصال)
    متغير مضغوط: نص = قراءة_ملف("$TMP/body.gz")
    متغير جسم: نص = "HTTP/1.1 200 OK\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Encoding: gzip\r\nTransfer-Encoding: chunked\r\n\r\n"
    جسم += "$HEX\r\n" + مضغوط + "\r\n0\r\n\r\n"
    أرسل_بايتات(اتصال، جسم)
    أغلق(اتصال)

متغير ع = شغّل_خيط("خدمة")
متغير الميناء: نص = استقبل_من_قناة(القناة)
متغير ر = جلب("http://127.0.0.1:" + الميناء + "/"، "GET"، {}، ""، ٥٠٠٠، خطأ)
اطبع(ر.الجسم)
انتظر_خيط(ع)
EOF
    out="$(run "$TMP/gz.tbn")"
    if [ "$out" = "مرحبا بالعالم من تبيان" ]; then
        ok "chunked and gzip response is decoded"
    else
        bad "chunked and gzip response is decoded [$(flat "$out")]"; cat "$TMP/err"
    fi
else
    skip - "chunked and gzip response is decoded (gzip absent)"
fi

# ============ ٣) متابعة التحويل ٣٠٢ ============
cat > "$TMP/redir.tbn" <<EOF
استورد "خادم"
استورد "شبكة"
استورد "خيوط"
استورد "نصوص"

ثابت القناة: صحيح = قناة()

دالة خدمة():
    متغير خ: صحيح = ابدأ(٠)
    أرسل_لقناة(القناة، صحيح_إلى_نص(المنفذ(خ)))
    متغير أ: صحيح = اقبل(خ)
    اقرأ_طلب(أ)
    أرسل_بايتات(أ، "HTTP/1.1 302 Found\r\nLocation: /ثان\r\nContent-Length: 0\r\nConnection: close\r\n\r\n")
    أغلق(أ)
    متغير ب: صحيح = اقبل(خ)
    متغير ط = اقرأ_طلب(ب)
    رد_نص(ب، "وصلت إلى " + ط.المسار)
    أغلق(ب)

متغير ع = شغّل_خيط("خدمة")
متغير الميناء: نص = استقبل_من_قناة(القناة)
متغير ر = جلب("http://127.0.0.1:" + الميناء + "/أول"، "GET"، {}، ""، ٥٠٠٠، صح)
اطبع(ر.الجسم)
انتظر_خيط(ع)
EOF
out="$(run "$TMP/redir.tbn")"
if [ "$out" = "وصلت إلى /ثان" ]; then
    ok "302 redirect is followed to the new location"
else
    bad "302 redirect is followed to the new location [$(flat "$out")]"; cat "$TMP/err"
fi

# ============ ٤) المهلة ============
cat > "$TMP/slow.tbn" <<EOF
استورد "خادم"
استورد "شبكة"
استورد "خيوط"
استورد "نصوص"
استورد "نظام"

ثابت القناة: صحيح = قناة()

دالة خدمة():
    متغير خ: صحيح = ابدأ(٠)
    أرسل_لقناة(القناة، صحيح_إلى_نص(المنفذ(خ)))
    متغير اتصال: صحيح = اقبل(خ)
    اقرأ_طلب(اتصال)
    نوم(٣٠٠٠)
    رد_نص(اتصال، "متأخر")
    أغلق(اتصال)

متغير ع = شغّل_خيط("خدمة")
متغير الميناء: نص = استقبل_من_قناة(القناة)
حاول:
    جلب("http://127.0.0.1:" + الميناء + "/"، "GET"، {}، ""، ٥٠٠، خطأ)
    اطبع("بلا مهلة")
التقط (رسالة):
    لو يحتوي_نص(رسالة، "انتهت المهلة"):
        اطبع("مهلة")
    وإلا:
        اطبع(رسالة)
انتظر_خيط(ع)
EOF
out="$(run "$TMP/slow.tbn")"
if [ "$out" = "مهلة" ]; then
    ok "timeout reports a clear Arabic error"
else
    bad "timeout reports a clear Arabic error [$(flat "$out")]"; cat "$TMP/err"
fi

# ============ ٥) رد مشوّه ============
cat > "$TMP/garbage.tbn" <<EOF
استورد "خادم"
استورد "شبكة"
استورد "خيوط"
استورد "نصوص"

ثابت القناة: صحيح = قناة()

دالة خدمة():
    متغير خ: صحيح = ابدأ(٠)
    أرسل_لقناة(القناة، صحيح_إلى_نص(المنفذ(خ)))
    متغير اتصال: صحيح = اقبل(خ)
    اقرأ_طلب(اتصال)
    أرسل_بايتات(اتصال، "أنا لست HTTP\r\n\r\n")
    أغلق(اتصال)

متغير ع = شغّل_خيط("خدمة")
متغير الميناء: نص = استقبل_من_قناة(القناة)
حاول:
    جلب("http://127.0.0.1:" + الميناء + "/"، "GET"، {}، ""، ٥٠٠٠، خطأ)
    اطبع("قبل ردًا مشوّهًا")
التقط (رسالة):
    لو يحتوي_نص(رسالة، "رد مشوّه"):
        اطبع("مشوّه")
    وإلا:
        اطبع(رسالة)
انتظر_خيط(ع)
EOF
out="$(run "$TMP/garbage.tbn")"
if [ "$out" = "مشوّه" ]; then
    ok "malformed response is rejected"
else
    bad "malformed response is rejected [$(flat "$out")]"; cat "$TMP/err"
fi

# ============ ٦) مخطط غير مدعوم ============
cat > "$TMP/scheme.tbn" <<EOF
استورد "شبكة"
استورد "نصوص"
حاول:
    جلب_رابط("ftp://example.com/x")
    اطبع("قبل مخططًا غريبًا")
التقط (رسالة):
    لو يحتوي_نص(رسالة، "غير مدعوم"):
        اطبع("مرفوض")
    وإلا:
        اطبع(رسالة)
EOF
out="$(run "$TMP/scheme.tbn")"
if [ "$out" = "مرفوض" ]; then
    ok "unsupported scheme is rejected"
else
    bad "unsupported scheme is rejected [$(flat "$out")]"; cat "$TMP/err"
fi

# ============ ٧) فشل DNS ============
if [ "$HAVE_NET" = 1 ]; then
    cat > "$TMP/dns.tbn" <<EOF
استورد "شبكة"
استورد "نصوص"
حاول:
    جلب("http://no-such-host-tibyan.invalid/"، "GET"، {}، ""، ٤٠٠٠، خطأ)
    اطبع("قبل اسمًا غير موجود")
التقط (رسالة):
    لو يحتوي_نص(رسالة، "تعذر حل اسم المضيف"):
        اطبع("فشل")
    وإلا:
        اطبع(رسالة)
EOF
    out="$(run "$TMP/dns.tbn")"
    if [ "$out" = "فشل" ]; then
        ok "dns failure reports a clear Arabic error"
    else
        bad "dns failure reports a clear Arabic error [$(flat "$out")]"; cat "$TMP/err"
    fi
else
    skip - "dns failure reports a clear Arabic error (no network)"
fi

# ============ ٨) إبقاء الاتصال: طلبان على اتصال واحد ============
cat > "$TMP/keep.tbn" <<EOF
استورد "خادم"
استورد "شبكة"
استورد "خيوط"
استورد "نصوص"

ثابت القناة: صحيح = قناة()

دالة خدمة():
    متغير خ: صحيح = ابدأ(٠)
    أرسل_لقناة(القناة، صحيح_إلى_نص(المنفذ(خ)))
    متغير اتصال: صحيح = اقبل(خ)
    طالما صح:
        متغير ط = اقرأ_طلب(اتصال)
        لو طول_نص(ط.الطريقة) == ٠:
            كسر
        متغير إبقاء: منطقي = يبقى_الاتصال(ط)
        رد_مبقى(اتصال، ٢٠٠، "text/plain; charset=utf-8"، "hello " + ط.المسار، إبقاء)
        لو ليس إبقاء:
            كسر
    أغلق(اتصال)

دالة اقرأ_رد(عميل: صحيح):
    اطبع(استقبل_نص(عميل))
    متغير س: نص = استقبل_نص(عميل)
    طالما طول_نص(س) > ٠:
        س = استقبل_نص(عميل)
    اطبع(استقبل_بايتات(عميل، ٨))

متغير ع = شغّل_خيط("خدمة")
متغير الميناء: نص = استقبل_من_قناة(القناة)
متغير عميل: صحيح = اتصل_بمنفذ("127.0.0.1"، نص_إلى_صحيح(الميناء))
أرسل_نص(عميل، "GET /a HTTP/1.1")
أرسل_نص(عميل، "Connection: keep-alive")
أرسل_نص(عميل، "")
اقرأ_رد(عميل)
أرسل_نص(عميل، "GET /b HTTP/1.1")
أرسل_نص(عميل، "")
أرسل_نص(عميل، "")
اقرأ_رد(عميل)
أغلق_مقبس(عميل)
انتظر_خيط(ع)
EOF
out="$(run "$TMP/keep.tbn")"
if [ "$out" = "HTTP/1.1 200 OK
hello /a
HTTP/1.1 200 OK
hello /b" ]; then
    ok "keep-alive serves two requests on one connection"
else
    bad "keep-alive serves two requests on one connection [$(flat "$out")]"; cat "$TMP/err"
fi

# ============ ٩) https حقيقي ============
if [ "$HAVE_SSL" = 1 ] && [ "$HAVE_NET" = 1 ]; then
    cat > "$TMP/real.tbn" <<EOF
استورد "شبكة"
استورد "نصوص"
متغير صفحة: نص = جلب_رابط("https://example.com")
اطبع(يحتوي_نص(صفحة، "Example Domain"))
متغير ر = جلب("https://example.com/"، "HEAD"، {}، ""، ٢٠٠٠٠، صح)
اطبع(ر.الحالة)
EOF
    out="$(run "$TMP/real.tbn")"
    if [ "$out" = "صح
٢٠٠" ]; then
        ok "https fetch works against a real site"
    else
        bad "https fetch works against a real site [$(flat "$out")]"; cat "$TMP/err"
    fi
else
    skip - "https fetch works against a real site (needs network and openssl)"
fi

# ============ ١٠) خادم https محلي وPOST ذهابًا وعودة ============
if [ "$HAVE_SSL" = 1 ] && [ "$HAVE_TOOL" = 1 ]; then
    cat > "$TMP/tls.tbn" <<EOF
استورد "خادم"
استورد "شبكة"
استورد "خيوط"
استورد "نصوص"

ثابت القناة: صحيح = قناة()

دالة خدمة():
    متغير خ = ابدأ_مؤمّن(٠، "$TMP/cert.pem"، "$TMP/key.pem")
    أرسل_لقناة(القناة، صحيح_إلى_نص(المنفذ(خ)))
    متغير اتصال: صحيح = اقبل_مؤمّن(خ)
    لو اتصال == ٠:
        الراجع
    متغير ط = اقرأ_طلب(اتصال)
    رد_نص(اتصال، ط.الطريقة + " " + ط.الجسم)
    أغلق(اتصال)
    أغلق_مقبس(خ)

متغير ع = شغّل_خيط("خدمة")
متغير الميناء: نص = استقبل_من_قناة(القناة)
ثقة_جذر("$TMP/cert.pem")
متغير ر = جلب("https://127.0.0.1:" + الميناء + "/echo"، "POST"، {"Content-Type": "text/plain"}، "مرحبا"، ٨٠٠٠، خطأ)
اطبع(ر.الحالة)
اطبع(ر.الجسم)
انتظر_خيط(ع)
EOF
    out="$(run "$TMP/tls.tbn")"
    if [ "$out" = "٢٠٠
POST مرحبا" ]; then
        ok "local https server answers a POST round-trip"
    else
        bad "local https server answers a POST round-trip [$(flat "$out")]"; cat "$TMP/err"
    fi

    # ============ ١١) رفض شهادة غير موثوقة ============
    cat > "$TMP/bad.tbn" <<EOF
استورد "خادم"
استورد "شبكة"
استورد "خيوط"
استورد "نصوص"

ثابت القناة: صحيح = قناة()

دالة خدمة():
    متغير خ = ابدأ_مؤمّن(٠، "$TMP/cert.pem"، "$TMP/key.pem")
    أرسل_لقناة(القناة، صحيح_إلى_نص(المنفذ(خ)))
    متغير اتصال: صحيح = اقبل_مؤمّن(خ)
    لو اتصال == ٠:
        الراجع
    اقرأ_طلب(اتصال)
    رد_نص(اتصال، "كان يجب ألا يصل")
    أغلق(اتصال)

متغير ع = شغّل_خيط("خدمة")
متغير الميناء: نص = استقبل_من_قناة(القناة)
حاول:
    جلب("https://127.0.0.1:" + الميناء + "/echo"، "POST"، {}، "مرحبا"، ٨٠٠٠، خطأ)
    اطبع("قبل شهادة مجهولة")
التقط (رسالة):
    لو يحتوي_نص(رسالة، "شهادة الخادم غير موثوقة"):
        اطبع("مرفوضة")
    وإلا:
        اطبع(رسالة)
انتظر_خيط(ع)
EOF
    out="$(run "$TMP/bad.tbn")"
    if [ "$out" = "مرفوضة" ]; then
        ok "untrusted certificate is rejected with a clear error"
    else
        bad "untrusted certificate is rejected with a clear error [$(flat "$out")]"; cat "$TMP/err"
    fi
else
    skip - "local https server answers a POST round-trip (needs openssl)"
    skip - "untrusted certificate is rejected with a clear error (needs openssl)"
fi

echo "---"
echo "passed: $PASS, failed: $FAIL"
[ "$FAIL" -eq 0 ]
