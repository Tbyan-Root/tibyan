#!/usr/bin/env python3
"""يولّد الأقسام المولّدة في AGENTS.md من مصدر اللغة نفسه.

الفكرة: AGENTS.md مرجع لموديلات الذكاء الاصطناعي تكتب تبيان. أي توقيع مكتوب
بيده يتقادم ويصير معلومة غلط، فتكتب الموديلات كودًا لا يترجم. لذلك:

- الكلمات المحجوزة: تُقرأ من جدول KEYWORDS في src/lexer.c.
- الأنواع الثمانية: من مدخلات TK_TYPE في الجدول نفسه.
- جدول الدوال: التوقيع من src/stdlib.c (سجلات B/B0) ومن src/lib/*.tbn،
  والوصف من جداول «ما تفعله» في دليل/*.md — أي وصف مكتوب في الريبو نفسه،
  لا وصفًا من عندنا. الوظائف التي لم يصفها الدليل بعد موصوفة في EXTRA_DESC
  ومتحقَّق منها بالتشغيل (اسمها وتوقيعها من المصدر، والوصف وصف سلوك جُرّب).

يكتب الملفين: AGENTS.md في الجذر، وeditor/vscode/assets/AGENTS.md (نسخة إضافة
VS Code) بنفس المحتوى بالضبط.

الاستخدام:
  python3 tools/gen_agents_md.py            # يعيد كتابة الأقسام في الملفين
  python3 tools/gen_agents_md.py --check    # يفشل لو اختلف أي ملف عن المصدر أو عن الآخر
"""
import glob
import io
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
os.chdir(ROOT)

DOC = 'AGENTS.md'
# نسخة إضافة VS Code: الإضافة تحقن هذا الملف في أي مشروع فيه ملفات .tbn،
# فالنسختان يجب أن تكونا متطابقتين بايتًا ببايت، والفحص يفرض ذلك.
COPY = 'editor/vscode/assets/AGENTS.md'
BEGIN = '<!-- بداية: مولّد من المصدر، لا تعدّله بيدك. شغّل tools/gen_agents_md.py -->'
END = '<!-- نهاية -->'

AR_TYPE = {
    'TY_INT': 'صحيح', 'TY_DOUBLE': 'عشري', 'TY_BOOL': 'منطقي', 'TY_STRING': 'نص',
    'TY_LIST': 'قائمة', 'TY_MAP': 'قاموس', 'TY_ANY': 'أي', 'TY_VOID': 'لا يُرجع',
    'TY_UNKNOWN': 'أي', 'TY_STRUCT': 'بنية',
}


def ar(t):
    t = t.strip()
    if t == 'فراغ':
        return 'لا يُرجع'
    return AR_TYPE.get(t, t)


# ---------------------------------------------------------------- المصدر: الدوال

def load_builtins():
    """سجلات B()/B0() في src/stdlib.c: الاسم ← (الوحدة، النوع الراجع، أنواع المعاملات)."""
    src = io.open('src/stdlib.c', encoding='utf-8').read()
    entries, buf = [], None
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
    out = {}
    for line in entries:
        m = re.match(r'\s*B(0)?\((.*)\),\s*$', line)
        if not m:
            continue
        args = [a.strip() for a in m.group(2).split(',')]
        if m.group(1):
            if len(args) < 4:
                continue
            lib, name, _csym, ret = args[0], args[1], args[2], args[3]
            params = []
        else:
            if len(args) < 5:
                continue
            lib, name, _csym, ret = args[0], args[1], args[2], args[3]
            params = args[4:]
        name = name.strip('"')
        lib = None if lib == 'NULL' else lib.strip('"')
        out[name] = (lib, ar(ret), [ar(p) for p in params])
    return out


def load_tibyan_libs():
    """دوال src/lib/*.tbn المكتوبة بتبيان: الاسم ← (الوحدة، النوع الراجع، أنواع المعاملات)."""
    out = {}
    for path in sorted(glob.glob('src/lib/*.tbn')):
        lib = os.path.basename(path)[:-4]
        for line in io.open(path, encoding='utf-8'):
            m = re.match(r'^دالة ([^(]+)\((.*)\)\s*(.*?):\s*$', line)
            if not m:
                continue
            name, raw, ret = m.group(1).strip(), m.group(2).strip(), m.group(3).strip()
            types = []
            if raw:
                for p in re.split(r'[،,]', raw):
                    p = p.strip()
                    if not p:
                        continue
                    types.append(ar(p.split(':', 1)[1]) if ':' in p else 'أي')
            out[name] = (lib, ar(ret) if ret else 'أي', types)
    return out


def load_doc_descriptions():
    """جداول «ما تفعله» وعناوين الدوال في دليل/*.md: الاسم ← وصف في سطر."""
    out = {}
    for path in sorted(glob.glob('دليل/*.md')):
        text = io.open(path, encoding='utf-8').read()
        for line in text.split('\n'):
            m = re.match(r'^\| `([^`(]+)\((.*?)\)` \| ([^|]*) \| (.*?) \|\s*$', line)
            if not m:
                continue
            name, desc = m.group(1).strip(), m.group(4).strip()
            if desc and name not in out:
                out[name] = desc
        lines = text.split('\n')
        for i, line in enumerate(lines):
            m = re.match(r'^### `([^`(]+)\((.*?)\)\s*→\s*.+?`\s*$', line)
            if not m:
                continue
            name = m.group(1).strip()
            j = i + 1
            while j < len(lines) and not lines[j].strip():
                j += 1
            if j < len(lines):
                desc = lines[j].strip()
                if desc and not desc.startswith('```') and name not in out:
                    out[name] = desc
    return out


# وصف مختصر لأسماء لم يصفها الدليل بعد. كل واحد منها جُرّب بالتشغيل قبل كتابته،
# والتوقيع المعروض في الجدول يبقى من المصدر لا من هنا.
EXTRA_DESC = {
    'أنشئ_مجلد': 'ينشئ مجلدًا (ومساره الأب) ويُرجع صح عند النجاح.',
    'قائمة_ملفات': 'أسماء الملفات والمجلدات داخل مجلد، بلا مسارات.',
    'صف_واحد': 'أول صف من الاستعلام قاموسًا، أو `عدم` لو لا نتيجة.',
    'جيسون_تحليل': 'يحوّل نص JSON إلى قاموس أو قائمة أو رقم أو نص.',
    'جيسون_توليد': 'يحوّل أي قيمة إلى نص JSON بأرقام غربية صالحة.',
    'طول_بايتات': 'عدد بايتات النص في UTF-8 (الحرف العربي بايتان)، للشبكة والملفات.',
}

# ---------------------------------------------------------------- التوليد: الدوال

# أهم الدوال لموديل يكتب برنامجًا، مرتّبة بالوحدة. العدد الكلي بين ٤٠ و٦٠.
GROUPS = [
    ('دائمًا متاحة — بلا استيراد', None, [
        'تحويل_نص', 'اقرأ', 'تأكد', 'أرقام_غربية',
    ]),
    ('نظام', 'نظام', ['وسائط', 'تشغيل', 'خروج', 'نوم']),
    ('ملفات', 'ملفات', [
        'قراءة_ملف', 'كتابة_ملف', 'إلحاق_ملف', 'وجود_ملف', 'حذف_ملف',
        'أنشئ_مجلد', 'قائمة_ملفات',
    ]),
    ('نصوص', 'نصوص', [
        'طول_نص', 'طول_بايتات', 'جزء_نص', 'يحتوي_نص', 'استبدال_نص',
        'تقسيم_نص', 'قص_نص', 'صحيح_إلى_نص', 'نص_إلى_صحيح',
    ]),
    ('مجموعات', 'مجموعات', [
        'طول_قائمة', 'أضف', 'احذف_من_قائمة', 'يحتوي_قائمة', 'فرز_قائمة',
        'دمج_قائمة', 'مفاتيح_قاموس', 'قيمة_قاموس', 'يحتوي_قاموس',
    ]),
    ('بيانات (JSON)', 'بيانات', [
        'جيسون_تحليل', 'جيسون_توليد', 'جيسون_قيمة', 'سطر_بيانات',
    ]),
    ('تشفير', 'تشفير', ['بصمة_شا256', 'ترميز_قاعدة64']),
    ('وقت', 'وقت', ['الآن', 'وقت_نص']),
    ('حساب', 'حساب', ['جذر', 'تقريب']),
    ('قاعدة (SQLite)', 'قاعدة', [
        'افتح_قاعدة', 'أغلق_قاعدة', 'أنشئ_جدول', 'أضف_صف', 'استعلم',
        'استعلم_بقيم', 'نفّذ_أمر_بقيم', 'صف_واحد',
    ]),
    ('خادم (HTTP)', 'خادم', [
        'ابدأ', 'المنفذ', 'اقبل', 'اقرأ_طلب', 'رد_نص', 'رد_جيسون', 'رد_خطأ', 'أغلق',
    ]),
    ('شبكة', 'شبكة', ['جلب_رابط']),
]


def render_functions():
    builtins = load_builtins()
    tib = load_tibyan_libs()
    docs = load_doc_descriptions()
    docs.update({k: v for k, v in EXTRA_DESC.items() if k not in docs})

    rows, seen, missing = [], set(), []
    for _title, lib, names in GROUPS:
        for name in names:
            src = tib.get(name) or builtins.get(name)
            if src is None:
                missing.append(name)
                continue
            slib, ret, params = src
            desc = docs.get(name)
            if not desc:
                missing.append(name + ' (بلا وصف في الدليل)')
                continue
            if name in seen:
                raise SystemExit('FAIL - الدالة %s مكرّرة في الجدول' % name)
            seen.add(name)
            sig = '%s(%s)' % (name, '، '.join(params))
            rows.append('| `%s` | %s | %s | %s |'
                        % (sig, ret, slib or '—', desc))

    if missing:
        raise SystemExit('FAIL - أسماء في الجدول بلا أصل في المصدر أو الدليل: %s'
                         % '، '.join(missing))
    if not 40 <= len(rows) <= 60:
        raise SystemExit('FAIL - عدد الدوال في الجدول %d، والمطلوب بين ٤٠ و٦٠' % len(rows))
    head = ['| الدالة | ترجع | استيراد | ما تفعله |', '|---|---|---|---|']
    return '\n'.join(head + rows), len(rows)


# ---------------------------------------------------------------- التوليد: الكلمات

# معنى كل نوع رمز في lexer.h. أي نوع رمز جديد في المصدر بلا معنى هنا يفشل التوليد،
# فلا تبقى كلمة محجوزة بلا شرح.
KIND_MEANING = {
    'TK_VAR': 'إعلان متغير',
    'TK_TRUE': 'الصواب المنطقي',
    'TK_FALSE': 'الخطأ المنطقي',
    'TK_FUNC': 'تعريف دالة',
    'TK_RETURN': 'إرجاع قيمة من دالة',
    'TK_IF': 'شرط',
    'TK_IF_EXPR': 'شرط كتعبير: `قيمة إذا شرط وإلا قيمة`',
    'TK_ELSE': 'الفرع الآخر',
    'TK_WHILE': 'تكرار ما دام الشرط صحيحًا',
    'TK_PRINT': 'طباعة سطر',
    'TK_IMPORT': 'استيراد مكتبة',
    'TK_FOREACH': 'تكرار على عناصر',
    'TK_IN': 'عضوية في قائمة أو قاموس، أو مدى `١..١٠`',
    'TK_EXTERN': 'ربط دالة C خارجية',
    'TK_BREAK': 'خروج من الحلقة',
    'TK_CONTINUE': 'تخطّي دورة في الحلقة',
    'TK_CONST': 'ثابت لا يتغير',
    'TK_SWITCH': 'اختيار بين حالات',
    'TK_CASE': 'حالة داخل الاختيار',
    'TK_DEFAULT': 'الحالة الافتراضية',
    'TK_TRY': 'بداية محاولة',
    'TK_CATCH': 'التقاط الخطأ',
    'TK_DO': 'تكرار مرة على الأقل: `كرّر:` … `بينما شرط`',
    'TK_STRUCT': 'تعريف بنية (سجل)',
    'TK_ENUM': 'تعداد خيارات',
    'TK_NULL': 'قيمة عدم',
    'TK_WRITE': 'طباعة بلا نزول سطر',
    'TK_STEP': 'خطوة المدى: `لكل ع في ١..١٠ خطوة ٢:`',
    'TK_AND': 'و المنطقية',
    'TK_OR': 'أو المنطقية',
    'TK_NOT': 'ليس للنفي',
    'TK_PASS': 'كتلة فارغة مقصودة',
}

TYPE_MEANING = {
    'TY_INT': ('صحيح', 'عدد بلا كسور، ٦٤ بت', '`٤٢`، `-٧`'),
    'TY_DOUBLE': ('عشري', 'عدد بكسور', '`٣٫٥`، `0.5`'),
    'TY_BOOL': ('منطقي', 'صح أو خطأ', '`صح`، `خطأ`'),
    'TY_STRING': ('نص', 'سلسلة حروف UTF-8', '`"مرحبا"`'),
    'TY_LIST': ('قائمة', 'قيم مرتّبة بفهرس من صفر', '`[١، ٢، ٣]`'),
    'TY_MAP': ('قاموس', 'مفتاح نص إلى قيمة', '`{"الاسم": "سارة"}`'),
    'TY_ANY': ('أي', 'أي نوع، يُفحص وقت التشغيل', '—'),
    'TY_VOID': ('فراغ', 'نوع إرجاع: لا قيمة', '—'),
}


def load_keywords():
    src = io.open('src/lexer.c', encoding='utf-8').read()
    m = re.search(r'static const Keyword KEYWORDS\[\] = \{(.*?)\n\};', src, re.S)
    if not m:
        raise SystemExit('FAIL - لم أجد جدول KEYWORDS في src/lexer.c')
    rows = []
    for kw, kind, ty in re.findall(r'\{"([^"]+)",\s*(TK_\w+),\s*(TY_\w+)\}', m.group(1)):
        rows.append((kw, kind, ty))
    if not rows:
        raise SystemExit('FAIL - جدول KEYWORDS فارغ')
    return rows


def render_words():
    kws = load_keywords()
    order, words = [], {}
    for kw, kind, _ty in kws:
        if kind == 'TK_TYPE':
            continue
        if kind not in words:
            words[kind] = []
            order.append(kind)
        words[kind].append(kw)

    unknown = [k for k in order if k not in KIND_MEANING]
    if unknown:
        raise SystemExit('FAIL - أنواع رموز بلا معنى في KIND_MEANING: %s' % '، '.join(unknown))

    out = ['| الكلمة المحجوزة | معناها |', '|---|---|']
    for kind in order:
        out.append('| %s | %s |' % ('، '.join('`%s`' % w for w in words[kind]),
                                    KIND_MEANING[kind]))
    return '\n'.join(out), sum(len(v) for v in words.values()), len(order)


def render_types():
    kws = load_keywords()
    rows, seen = [], []
    for kw, kind, ty in kws:
        if kind != 'TK_TYPE':
            continue
        if ty not in TYPE_MEANING:
            raise SystemExit('FAIL - نوع في المصدر بلا معنى في TYPE_MEANING: %s' % ty)
        if ty in seen:
            continue
        seen.append(ty)
        name, meaning, example = TYPE_MEANING[ty]
        if name != kw:
            raise SystemExit('FAIL - اسم النوع في المصدر %s يخالف الجدول %s' % (kw, name))
        rows.append('| `%s` | %s | %s |' % (name, meaning, example))
    if len(seen) != len(TYPE_MEANING):
        raise SystemExit('FAIL - عدد الأنواع في المصدر %d، وفي الجدول %d'
                         % (len(seen), len(TYPE_MEANING)))
    out = ['| النوع | معناه | قيم |', '|---|---|---|'] + rows
    return '\n'.join(out), len(seen)


def build():
    words, nwords, nkinds = render_words()
    types, ntypes = render_types()
    funcs, nfuncs = render_functions()
    blocks = [
        BEGIN,
        '## ٢. الكلمات المحجوزة (%d كلمة، %d معنى)' % (nwords, nkinds),
        '',
        'كلها محجوزة: لا تسمِّ متغيرًا أو دالة بأحدها.',
        '',
        words,
        '',
        '## ٣. الأنواع الثمانية',
        '',
        types,
        '',
        'التحويل الضمني الوحيد المسموح `صحيح` ← `عشري`. ما عدا ذلك حوّل صراحةً:',
        '`تحويل_نص` (أي قيمة إلى نص)، `صحيح_إلى_نص`، `نص_إلى_صحيح`، `نص_إلى_رقم`، `رقم_إلى_نص`.',
        '',
        '## ٤. أهم الدوال (%d دالة، بتوقيعها ووصفها)' % nfuncs,
        '',
        'التوقيع `اسم(نوع المعامل) ← النوع الراجع`. وكل دالة تحتاج `استورد "اسم_المكتبة"`',
        'قبل ندائها، وإلا فشل الترجمة برسالة تسمّي الوحدة. «—» تعني بلا استيراد.',
        '',
        'أشيع سبب لفشل الترجمة هو استيراد ناقص. لذلك: **استورد كل وحدة قد تستعملها** في أول',
        'الملف، فالوحدة غير المستعملة لا تضر (مجرّب: ١٦ وحدة في ملف واحد تعمل). أقلّه:',
        '',
        '```tibyan',
        'استورد "نظام"    # وسائط، تشغيل، خروج، نوم',
        'استورد "ملفات"   # قراءة وكتابة الملفات والمجلدات',
        'استورد "نصوص"    # النصوص والتحويل بين النص والعدد',
        'استورد "مجموعات" # القوائم والقواميس',
        'استورد "بيانات"  # JSON وسطور CSV',
        'استورد "قاعدة"   # SQLite',
        'استورد "خادم"    # خادم HTTP',
        '```',
        '',
        funcs,
        '',
        END,
    ]
    return '\n'.join(blocks), nwords, ntypes, nfuncs


def main():
    text, nwords, ntypes, nfuncs = build()
    check = '--check' in sys.argv[1:]

    if not os.path.exists(DOC):
        raise SystemExit('FAIL - لا يوجد %s' % DOC)
    current = io.open(DOC, encoding='utf-8').read()
    if BEGIN not in current or END not in current:
        raise SystemExit('FAIL - علامتا التوليد غير موجودتين في %s' % DOC)
    head, rest = current.split(BEGIN, 1)
    _old, tail = rest.split(END, 1)
    fresh = head + text + tail

    if check:
        problems = []
        if fresh != current:
            problems.append('AGENTS.md لا يطابق المصدر: شغّل python3 tools/gen_agents_md.py')
        rows = re.findall(r'^\| `([^`(]+)\(', current, re.M)
        if len(rows) != len(set(rows)):
            problems.append('أسماء مكرّرة في جدول الدوال')
        if not os.path.exists(COPY):
            problems.append('نسخة إضافة VS Code غير موجودة: %s' % COPY)
        elif io.open(COPY, encoding='utf-8').read() != current:
            problems.append('نسخة إضافة VS Code تخالف AGENTS.md: %s' % COPY)
        if problems:
            for p in problems:
                print('FAIL - ' + p)
            print('---')
            print('passed: 0, failed: %d' % len(problems))
            return 1
        print('ok - AGENTS.md مطابق للمصدر (%d كلمة محجوزة، %d نوعًا، %d دالة)، '
              'ونسخة VS Code مطابقة' % (nwords, ntypes, nfuncs))
        print('---')
        print('passed: 1, failed: 0')
        return 0

    io.open(DOC, 'w', encoding='utf-8').write(fresh)
    os.makedirs(os.path.dirname(COPY), exist_ok=True)
    io.open(COPY, 'w', encoding='utf-8').write(fresh)
    print('كُتب %s و%s: %d كلمة محجوزة، %d نوعًا، %d دالة'
          % (DOC, COPY, nwords, ntypes, nfuncs))
    return 0


if __name__ == '__main__':
    sys.exit(main())
