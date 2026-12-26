#!/bin/sh
# يولّد قائمة كلمات البلاي جراوند من مصدر اللغة، فتبقى الإكمالات
# مطابقة لما يعرفه المترجم فعلًا. الكلمات العربية فقط، بلا رموز.
set -e
OUT="${1:?missing output path}"
TMP="$(mktemp)"
trap 'rm -f "$TMP"' EXIT

json_list() { awk 'BEGIN{first=1} {if(!first) printf ","; printf "\"%s\"", $0; first=0}'; }

# يبقي الكلمات العربية فقط: بعد حذف الشرطة السفلية لا يبقى حرف إنجليزي مطبوع
only_arabic() { awk '{ s=$0; gsub(/[0-9_]/,"",s); if (s !~ /[!-~]/ && length($0)>0) print }'; }

{
    grep -oE '\{"[^"]+", *TK_[A-Z_]+' src/lexer.c | sed 's/.*{"//;s/",.*//' \
        | only_arabic | sort -u > "$TMP"
    printf '{"keywords":[%s],' "$(json_list < "$TMP")"

    grep -oE '"[^"]+", *"tbn_[a-z0-9_]+"' src/stdlib.c | sed 's/^"//;s/",.*//' \
        | only_arabic | sort -u > "$TMP"
    printf '"builtins":[%s],' "$(json_list < "$TMP")"

    grep -oE '(عرّف|عرف|دالة) [^(]*' src/stdlib_tibyan.h | sed 's/^عرّف //;s/^عرف //;s/^دالة //' \
        | tr -d ' \r' | only_arabic | sort -u > "$TMP"
    printf '"libs":[%s]}\n' "$(json_list < "$TMP")"
} > "$OUT"
