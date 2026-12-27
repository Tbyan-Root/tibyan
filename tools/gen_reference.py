#!/usr/bin/env python3
"""يولّد مرجع الدوال الكامل من المصدر نفسه: src/stdlib.c وsrc/lib/*.tbn.

الفكرة: الدليل يجب أن يكون مطابقًا للكود دائمًا، فلا نكتب التواقيع بيدنا.
الاستخدام: python3 tools/gen_reference.py > دليل/مرجع-الدوال.md
"""
import io, re, glob, os, sys

AR = {
    'TY_INT': 'صحيح', 'TY_DOUBLE': 'عشري', 'TY_BOOL': 'منطقي', 'TY_STRING': 'نص',
    'TY_LIST': 'قائمة', 'TY_MAP': 'قاموس', 'TY_ANY': 'أي', 'TY_VOID': 'لا يُرجع',
    'TY_UNKNOWN': 'أي', 'TY_STRUCT': 'بنية', 'فراغ': 'لا يُرجع',
}
def ar(t):
    t = t.strip()
    if t == 'فراغ':
        return 'لا يُرجع'
    return AR.get(t, t)

src = io.open('src/stdlib.c', encoding='utf-8').read()
builtins = {}   # lib -> [(name, ret, [params])]
# سجلات B() قد تنكسر على سطرين في المصدر، فنجمع السطر وتوابعه قبل التحليل،
# وإلا اختفى اسم الدالة من الجدول المولّد بلا أثر.
entries = []
buf = None
for line in src.split('\n'):
    if buf is None:
        if not re.match(r'\s*B0?\(', line):
            continue
        buf = line
    else:
        buf = buf + ' ' + line.strip()
    if re.search(r'\),\s*$', buf):
        entries.append(buf)
        buf = None
for line in entries:
    m = re.match(r'\s*B(0)?\((.*)\),\s*$', line)
    if not m:
        continue
    zero = m.group(1) == '0'
    args = [a.strip() for a in m.group(2).split(',')]
    if zero:
        if len(args) < 4:
            continue
        lib, name, csym, ret = args[0], args[1], args[2], args[3]
        params = []
    else:
        if len(args) < 5:
            continue
        lib, name, csym, ret = args[0], args[1], args[2], args[3]
        params = args[4:]
    lib = lib.strip('"') if lib != 'NULL' else 'دائمًا'
    name = name.strip('"')
    builtins.setdefault(lib, []).append((name, ar(ret), [ar(p) for p in params]))

# مكتبات مكتوبة بتبيان
tib = {}
structs = {}
for path in sorted(glob.glob('src/lib/*.tbn')):
    lib = os.path.basename(path)[:-4]
    txt = io.open(path, encoding='utf-8').read()
    fns = []
    in_struct = False
    for line in txt.split('\n'):
        m = re.match(r'^دالة ([^(]+)\((.*)\)\s*(.*?):\s*$', line)
        if m:
            name, raw, ret = m.group(1).strip(), m.group(2).strip(), m.group(3).strip()
            params = []
            if raw:
                for p in re.split(r'[،,]', raw):
                    p = p.strip()
                    if not p:
                        continue
                    params.append(p.replace(':', ': ').replace('  ', ' ').strip())
            fns.append((name, ret if ret else 'أي', params))
        m2 = re.match(r'^بنية ([^:]+):\s*$', line)
        if m2:
            cur = [m2.group(1).strip(), []]
            structs.setdefault(lib, []).append(cur)
            in_struct = True
            continue
        m3 = re.match(r'^    ([^:]+):\s*(.+?)\s*$', line)
        if m3 and structs.get(lib) and in_struct:
            structs[lib][-1][1].append('%s %s' % (m3.group(1).strip(), m3.group(2).strip()))
            continue
        in_struct = False
    tib[lib] = fns

order = ['نظام', 'ملفات', 'نصوص', 'بايتات', 'مجموعات', 'شبكة', 'بيانات', 'تشفير', 'وقت', 'حساب',
         'رياضيات', 'رسوميات', 'صور', 'واجهات', 'ويب', 'خادم', 'مقبس_ويب', 'متعدد_الأجزاء', 'توجيه', 'كوكيز',
         'جلسات', 'ملفات_ثابتة', 'تخزين', 'قاعدة', 'خيوط', 'بي_دي_إف', 'تعرف_النص',
         'اختبار']

out = []
out.append('# مرجع الدوال الكامل')
out.append('')
out.append('هذا الملف مولّد من مصدر اللغة نفسه (`tools/gen_reference.py` يقرأ `src/stdlib.c` و`src/lib/*.tbn`)،')
out.append('فكل دالة موجودة فعلًا، وكل توقيع مطابق للمترجم. الشرح والأمثلة في ملفات الأقسام.')
out.append('')
out.append('طريقة القراءة: `اسم_الدالة(نوع المعامل، نوع المعامل) ← نوع الناتج`.')
out.append('')
out.append('| النوع | معناه |')
out.append('|---|---|')
out.append('| `صحيح` | عدد بلا كسور |')
out.append('| `عشري` | عدد بكسور |')
out.append('| `منطقي` | `صح` أو `خطأ` |')
out.append('| `نص` | سلسلة حروف |')
out.append('| `قائمة` | قائمة قيم |')
out.append('| `قاموس` | مفاتيح نصية إلى قيم |')
out.append('| `أي` | أي نوع |')
out.append('| `لا يُرجع` | تعمل ولا تعطي قيمة |')
out.append('')

def section(title, rows):
    out.append('## ' + title)
    out.append('')
    out.append('| الدالة | ترجع |')
    out.append('|---|---|')
    for name, ret, params in rows:
        out.append('| `%s(%s)` | %s |' % (name, '، '.join(params), ret))
    out.append('')

for lib in order:
    if lib not in builtins and lib not in tib:
        continue
    out.append('## ' + lib)
    out.append('')
    if lib in builtins:
        out.append('### بدائيات C')
        out.append('')
        out.append('| الدالة | ترجع |')
        out.append('|---|---|')
        for name, ret, params in builtins[lib]:
            out.append('| `%s(%s)` | %s |' % (name, '، '.join(params), ret))
        out.append('')
    if lib in tib:
        if lib in builtins:
            out.append('### الواجهة المكتوبة بتبيان')
            out.append('')
            out.append('هذه هي التي تستخدمها عادة؛ البدائيات فوقها هي ما تنادي عليه من الداخل.')
            out.append('')
        out.append('| الدالة | ترجع |')
        out.append('|---|---|')
        for name, ret, params in tib[lib]:
            out.append('| `%s(%s)` | %s |' % (name, '، '.join(params), ar(ret)))
        out.append('')
    for sname, fields in structs.get(lib, []):
        out.append('**بنية `%s`:** %s.' % (sname, '، '.join('`%s`' % f for f in fields)))
        out.append('')

always = builtins.get('دائمًا', [])
if always:
    section('دوال متاحة دائمًا (بلا استيراد)', always)

text = '\n'.join(out) + '\n'
if '--write' in sys.argv[1:]:
    import os
    for path in ('دليل/مرجع-الدوال.md', 'editor/vscode/assets/مرجع-الدوال.md'):
        d = os.path.dirname(path)
        if d and not os.path.isdir(d):
            os.makedirs(d, exist_ok=True)
        io.open(path, 'w', encoding='utf-8').write(text)
    print('كُتب المرجع في %d ملفًا (%d سطرًا)' % (2, len(text.split('\n'))))
else:
    print(text)
