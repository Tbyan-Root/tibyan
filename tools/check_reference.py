#!/usr/bin/env python3
"""يتحقق أن دليل/مرجع-الدوال.md مطابق للمصدر: كل دالة في stdlib.c وفي
src/lib/*.tbn لها صف باسمها الصحيح، ولا صف باسم مختل أو ناقص.

السبب: الجدول مولّد، وخطأ في التوليد يخفي دوال أو يطبع أسماء غير أسمائها،
وذلك يمرّ بلا ملاحظة. هذا الفحص يجعله يفشل.
الاستخدام: python3 tools/check_reference.py
"""
import glob
import io
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
os.chdir(ROOT)

doc = io.open('دليل/مرجع-الدوال.md', encoding='utf-8').read()
rows = set(re.findall(r'^\| `([^`]+)\(', doc, re.M))

expected = set()
for path in glob.glob('src/lib/*.tbn'):
    for line in io.open(path, encoding='utf-8'):
        m = re.match(r'^دالة ([^(]+)\(', line)
        if m:
            expected.add(m.group(1).strip())

src = io.open('src/stdlib.c', encoding='utf-8').read()
for m in re.finditer(r'\sB0?\((?:NULL|"[^"]*"),\s*"([^"]+)"', src):
    expected.add(m.group(1))

missing = sorted(n for n in expected if n not in rows)
bad = sorted(r for r in rows if r.strip() in ('', 'n'))

problems = []
COPY = 'editor/vscode/assets/مرجع-الدوال.md'
if not os.path.exists(COPY):
    problems.append('نسخة الإضافة غير موجودة: %s' % COPY)
elif io.open(COPY, encoding='utf-8').read() != doc:
    problems.append('نسخة الإضافة تخالف المرجع: شغّل python3 tools/gen_reference.py --write')

if missing:
    problems.append('دوال في المصدر بلا صف في المرجع: %s' % '، '.join(missing))
if bad:
    problems.append('صفوف بأسماء غير صالحة: %s' % '، '.join(bad))

if problems:
    for p in problems:
        print('FAIL - ' + p)
    print('---')
    print('passed: 0, failed: %d' % len(problems))
    sys.exit(1)

print('ok - مرجع الدوال يطابق المصدر (%d دالة)' % len(expected))
print('---')
print('passed: 1, failed: 0')
