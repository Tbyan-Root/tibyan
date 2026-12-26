#!/bin/sh
# يولّد قائمة كلمات البلاي جراوند من مصدر اللغة، فتبقى الإكمالات
# مطابقة لما يعرفه المترجم فعلًا. الكلمات العربية فقط، بلا رموز.
set -e
OUT="${1:?missing output path}"
TMP="$(mktemp)"
trap 'rm -f "$TMP"' EXIT

json_list() { awk 'BEGIN{first=1} {if(!first) printf ","; printf "\"%s\"", $0; first=0}'; }

{
    grep -oE '\{"[^"]+", *TK_[A-Z_]+' src/lexer.c | sed 's/.*{"//;s/",.*//' \
        | grep -vE '[!-/:-@[\]^`{-~]|[[:space:]][[:space:]]' | sort -u > "$TMP"
    printf '{"keywords":[%s],' "$(json_list < "$TMP")"

    grep -oE '"[^"]+", *"tbn_[a-z0-9_]+"' src/stdlib.c | sed 's/^"//;s/",.*//' \
        | grep -vE '[!-/:-@[\]^`{-~]|[[:space:]][[:space:]]' | sort -u > "$TMP"
    printf '"builtins":[%s],' "$(json_list < "$TMP")"

    grep -oE '(عرّف|عرف) [^(]*' src/stdlib_tibyan.h | sed 's/^عرّف //;s/^عرف //' \
        | tr -d ' \r' | grep -vE '[!-/:-@[\]^`{-~]|[[:space:]][[:space:]]' | sort -u > "$TMP"
    printf '"libs":[%s]}\n' "$(json_list < "$TMP")"
} > "$OUT"
