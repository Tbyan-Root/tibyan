#!/usr/bin/env python3
"""يولّد مدخل مكتبة تبيان داخل src/stdlib_tibyan.h من ملفها المقروء في src/lib/.

الاستخدام: python3 tools/gen_lib_entry.py <اسم-المكتبة>
مثال:      python3 tools/gen_lib_entry.py ويب
"""
import io, sys, re

lib = sys.argv[1]
src = io.open('src/lib/%s.tbn' % lib, encoding='utf-8').read().rstrip() + '\n'
lines = []
for ln in src.split('\n'):
    e = ln.replace('\\', '\\\\').replace('"', '\\"')
    lines.append('     "%s\\n"' % e)
entry = '    {"%s",\n' % lib + '\n'.join(lines) + '},\n'

p = 'src/stdlib_tibyan.h'
h = io.open(p, encoding='utf-8').read()
marker_entry = '    {"%s",' % lib
if marker_entry not in h:
    # مكتبة جديدة: نضيف مدخلها قبل نهاية المصفوفة
    tail = '    {NULL, NULL}'
    i = h.index(tail)
    h = h[:i] + entry + h[i:]
    io.open(p, 'w', encoding='utf-8').write(h)
    print('added %s (%d lines)' % (lib, len(lines)))
    raise SystemExit(0)
start = h.index(marker_entry)
# نهاية المدخل: أول مدخل تالٍ أو نهاية المصفوفة، لا آخر المصفوفة دائمًا
end = len(h)
for marker in ('    {"', '    {NULL, NULL}'):
    i = h.find(marker, start + len('    {"%s",' % lib))
    if i != -1 and i < end:
        end = i
h = h[:start] + entry + h[end:]
io.open(p, 'w', encoding='utf-8').write(h)
print('updated %s (%d lines)' % (lib, len(lines)))
