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
import subprocess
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



# ---------------------------------------------------------------- المصدر: المكتبات

# ترتيب عرض المكتبات في الدليل: الأساسيات أولًا، ثم الشبكة، ثم البيانات،
# ثم ما يحتاج خدمة خارجية. المكتبة التي ليست هنا تفشل (لا مكتبة بلا شرح).
LIB_ORDER = [
    'نظام', 'ملفات', 'نصوص', 'بايتات', 'مجموعات', 'بيانات', 'تشفير', 'وقت', 'حساب',
    'رياضيات', 'رسوميات', 'صور', 'واجهات', 'بي_دي_إف', 'تعرف_النص',
    'قاعدة', 'تخزين', 'خيوط', 'اختبار',
    'شبكة', 'خادم', 'ويب', 'مقبس_ويب', 'متعدد_الأجزاء', 'توجيه', 'كوكيز', 'جلسات', 'ملفات_ثابتة',
]


def all_functions():
    """اسم الدالة ← (المكتبة، النوع الراجع، أنواع المعاملات) من المصدر كله."""
    out = {}
    for src in (load_tibyan_libs(), load_builtins()):
        for name, val in src.items():
            out.setdefault(name, val)
    return out


def libs_in_source():
    """المكتبات كما يعرفها المترجم: LIBS في stdlib.c زائد كل ملف في src/lib."""
    src = io.open('src/stdlib.c', encoding='utf-8').read()
    m = re.search(r'static const char \*LIBS\[\] = \{(.*?)\};', src, re.S)
    libs = re.findall(r'"([^"]+)"', m.group(1))
    for path in sorted(glob.glob('src/lib/*.tbn')):
        name = os.path.basename(path)[:-4]
        if name not in libs:
            libs.append(name)
    return libs


def lib_functions(fns):
    per = {}
    for name, (lib, ret, params) in fns.items():
        per.setdefault(lib, []).append((name, ret, params))
    for lib in per:
        per[lib].sort(key=lambda r: r[0])
    return per


# ---------------------------------------------------------------- تنفيذ الأمثلة

TIBYAN = './tibyan'
EXAMPLE_DIR = '/tmp/تبيان-agents'


def run_example(code, mode):
    """يترجم المثال (ويشغّله إن كان mode=run) ويرجع مخرجاته.

    الهدف: لا يصل إلى الدليل مثال لم يُترجم في هذه النسخة من اللغة. فإن
    كسرنا اللغة لاحقًا يفشل التوليد بدل أن يُكتب مثال لا يعمل.
    """
    if not os.path.exists(TIBYAN):
        raise SystemExit('FAIL - لا يوجد %s: ابنِ المترجم أولًا (make) ثم أعد التوليد' % TIBYAN)
    os.makedirs(EXAMPLE_DIR, exist_ok=True)
    path = os.path.join(EXAMPLE_DIR, 'مثال.tbn')
    io.open(path, 'w', encoding='utf-8').write(code.rstrip() + '\n')
    # check لا يكفي هنا: هو يرفض أيضًا ما يخالف تنسيق المنسّق. البناء يفحص
    # النحو والأنواع ويولّد C ويبنيه، وهو ما نريد إثباته للمثال.
    cmd = [TIBYAN, 'run', path] if mode == 'run' else [TIBYAN, 'build', path, '-o', path + '.bin']
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        raise SystemExit('FAIL - مثال لا يعمل (%s):\n%s\n--- المثال ---\n%s'
                         % (mode, (r.stderr or r.stdout).strip()[:1200], code))
    return r.stdout.rstrip('\n') if mode == 'run' else ''


def run_failing(code, want):
    """يتأكد أن الكود يفشل بالرسالة المتوقعة، وإلا فشل التوليد."""
    if not os.path.exists(TIBYAN):
        raise SystemExit('FAIL - لا يوجد %s: ابنِ المترجم أولًا (make)' % TIBYAN)
    os.makedirs(EXAMPLE_DIR, exist_ok=True)
    path = os.path.join(EXAMPLE_DIR, 'خطأ.tbn')
    io.open(path, 'w', encoding='utf-8').write(code.rstrip() + '\n')
    r = subprocess.run([TIBYAN, 'run', path], capture_output=True, text=True)
    msg = (r.stderr or '') + (r.stdout or '')
    if r.returncode == 0 or want not in msg:
        raise SystemExit('FAIL - مثال الخطأ لم يفشل بالرسالة المتوقعة «%s»:\n%s\n--- الكود ---\n%s'
                         % (want, msg.strip()[:800], code))
    first = msg.strip().split('\n')[0]
    # مسار الملف المؤقت يخص التوليد لا القارئ
    first = first.replace(path, 'برنامج.tbn')
    return first


def check_names(text, fns, keywords, extra=()):
    """كل نداء دالة مذكور في النص موجود في المصدر أو معرّف داخل المثال."""
    known = set(fns) | set(keywords) | set(extra)
    for name in re.findall(r'`([^`\s()]+)\(', text):
        if name not in known:
            raise SystemExit('FAIL - اسم دالة في الشرح ليس في المصدر: %s' % name)


# ---------------------------------------------------------------- التوليد: المكتبات

def render_libraries():
    import agents_guide
    fns = all_functions()
    per = lib_functions(fns)
    libs = libs_in_source()
    guide = agents_guide.LIB_GUIDE
    missing = [l for l in libs if l not in guide]
    extra = [l for l in guide if l not in libs]
    if missing or extra:
        raise SystemExit('FAIL - مكتبات بلا شرح: %s / شرح بلا مكتبة: %s'
                         % ('، '.join(missing), '، '.join(extra)))
    order = [l for l in LIB_ORDER if l in libs] + [l for l in libs if l not in LIB_ORDER]
    kws = [k for k, _kind, _ty in load_keywords()]

    blocks = []
    for lib in order:
        rows = per.get(lib, [])
        g = guide[lib]
        head = '### مكتبة «%s» — %d دالة' % (lib, len(rows))
        lines = [head, '', '**متى تستعملها:** ' + g['when'], '',
                 '**أهم دالة فيها:** `%s`.' % g['key'], '',
                 'الاستيراد: `استورد "%s"`. كل دالة تحتها تحتاجه، وإلا فشل الترجمة برسالة تسمّي الوحدة.' % lib, '']
        out = run_example(g['code'], g['mode'])
        lines.append('```tibyan')
        lines.append(g['code'].strip())
        lines.append('```')
        if g['mode'] == 'run':
            lines.append('```')
            lines.append(out if out else '(لا مخرجات)')
            lines.append('```')
        else:
            lines.append('_هذا المثال يُترجم ويُفحص عند توليد هذا الملف، ولا يُشغَّل هنا لأنه يحتاج منفذًا أو خدمة خارجية._')
        lines.append('')
        lines.append('| الدالة | ترجع |')
        lines.append('|---|---|')
        for name, ret, params in rows:
            lines.append('| `%s(%s)` | %s |' % (name, '، '.join(params), ret))
        lines.append('')
        text = '\n'.join(lines)
        check_names(text, fns, kws)
        blocks.append(text)
    return '\n'.join(blocks), len(order), sum(len(v) for v in per.values())



# شرح كل أمر: مفتاحه الكلمة الأولى بعد tibyan. الأمر الجديد في main.c بلا
# شرح هنا يفشل التوليد، فلا يبقى أمر في الدليل بلا بيان.
CMD_DESC = {
    'build': 'يترجم إلى C ثم يبني ملفًا تنفيذيًا. يحتاج مترجم C.',
    'run': 'يترجم ويشغّل في خطوة. كل ما بعد اسم الملف وسائط للبرنامج، و`--` بعده يعيد بقية السطر لخيارات المترجم. يحتاج مترجم C.',
    'edit': 'محرر طرفي عربي من اليمين إلى اليسار.',
    'check': 'فحص النحو والأنواع والاستيراد بلا بناء (لا يحتاج مترجم C). بوابة صحة لا شكل: ما يقبله `run` يقبله، ومواضع التنسيق تنبيه بلا فشل؛ ولبوابة الشكل `fmt --check`.',
    'bench': 'يقيس زمن التشغيل بعدة مرات.',
    'fmt': 'المنسّق: يصلح البادئة والفاصلة والأقواس بلا تغيير المعنى.',
    'doc': 'يولّد مرجعًا من تعليقات ### في الكود.',
    'watch': 'يعيد البناء والتشغيل عند حفظ الملف.',
    'repl': 'جلسة تفاعلية.',
    'lsp': 'خادم لغة JSON-RPC على stdio للمحررات.',
    'test': 'يشغّل ملفات *.اختبار.tbn ويطبع تقريرًا عربيًا.',
    'init': 'ينشئ بيان حزمة تبيان.حزمة.',
    'add': 'يجلب اعتمادًا من git إلى مكتبات/ ويثبّت التزامه وترخيصه.',
    'update': 'يعيد حلّ اعتماد مثبّت ويحدّثه.',
    'remove': 'يحذف اعتمادًا من البيان ومن مكتبات/.',
    'list': 'يعرض الاعتماديات المثبتة.',
    'search': 'يبحث في فهرس الحزم المنسّق بلا خادم.',
    'vendor': 'يورّد الاعتماديات داخل المشروع بلا .git.',
    'check-license': 'يفشل عند غياب ترخيص المشروع أو أي اعتماد.',
    '--help': 'يطبع الاستخدام.',
}

# ---------------------------------------------------------------- التوليد: أوامر المترجم

def render_commands():
    src = io.open('src/main.c', encoding='utf-8').read()
    cmds = []
    for m in re.finditer(r'puts\("  (tibyan [^"]*)"\);', src):
        line = m.group(1).replace('\\"', '"')
        cmds.append(re.sub(r' {2,}', ' ', line).strip())
    if len(cmds) < 8:
        raise SystemExit('FAIL - لم أجد أوامر المترجم في src/main.c (وجدت %d)' % len(cmds))
    lines = ['| الأمر | ما يفعله |', '|---|---|']
    for c in cmds:
        word = c.split()[1] if len(c.split()) > 1 else c
        if word not in CMD_DESC:
            raise SystemExit('FAIL - أمر بلا شرح في CMD_DESC: %s' % c)
        lines.append('| `%s` | %s |' % (c, CMD_DESC[word]))
    return '\n'.join(lines), len(cmds)


def render_rules(fns):
    """قواعد اللغة: كل قاعدة بمثال يُترجم (ويُشغَّل إن أمكن) عند التوليد."""
    import agents_text
    kws = [k for k, _kind, _ty in load_keywords()]
    out = []
    for title, text, code, mode in agents_text.RULES:
        out.append('### ' + title)
        out.append(text)
        out.append('')
        res = run_example(code, mode)
        out.append('```tibyan')
        out.append(code.strip())
        out.append('```')
        if mode == 'run' and res:
            out.append('```')
            out.append(res)
            out.append('```')
        out.append('')
        check_names(text + '\n' + code, fns, kws)
    return '\n'.join(out), len(agents_text.RULES)


def render_traps(fns):
    """الأخطاء الشائعة: كل واحد بمثال فاشل جُرّب أن يفشل بهذه الرسالة."""
    import agents_text
    kws = [k for k, _kind, _ty in load_keywords()]
    out = []
    for title, wrong, want, fix, right in agents_text.TRAPS:
        msg = run_failing(wrong, want)
        if right:
            run_example(right, 'run' if right.startswith('#!run\n') is False else 'run')
        out.append('**%s**' % title)
        out.append('')
        out.append('```tibyan')
        out.append(wrong.strip())
        out.append('```')
        out.append('الخطأ: `%s`' % msg)
        out.append('')
        out.append('الصواب: %s' % fix)
        out.append('')
        check_names(wrong + '\n' + fix, fns, kws)
    return '\n'.join(out), len(agents_text.TRAPS)


def render_recipes(fns):
    """وصفات: مهمة شائعة كاملة، يُترجم مثالها ويُشغَّل إن أمكن."""
    import agents_text
    kws = [k for k, _kind, _ty in load_keywords()]
    out = []
    for title, text, code, mode in agents_text.RECIPES:
        res = run_example(code, mode)
        out.append('### ' + title)
        out.append(text)
        out.append('')
        out.append('```tibyan')
        out.append(code.strip())
        out.append('```')
        if mode == 'run' and res:
            out.append('```')
            out.append(res)
            out.append('```')
        out.append('')
        check_names(text + '\n' + code, fns, kws)
    return '\n'.join(out), len(agents_text.RECIPES)


def build():
    words, nwords, nkinds = render_words()
    types, ntypes = render_types()
    funcs, nfuncs = render_functions()
    libs, nlibs, nlibfns = render_libraries()
    cmds, ncmds = render_commands()
    fns = all_functions()
    rules, nrules = render_rules(fns)
    traps, ntraps = render_traps(fns)
    recipes, nrecipes = render_recipes(fns)
    stats = dict(words=nwords, kinds=nkinds, types=ntypes, funcs=nfuncs,
                 libs=nlibs, libfns=nlibfns, cmds=ncmds, rules=nrules,
                 traps=ntraps, recipes=nrecipes)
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
        '## ٥. كل مكتبات اللغة ودوالها (%d مكتبة، %d دالة)' % (nlibs, nlibfns),
        '',
        'هذا القسم كامل: كل مكتبة في اللغة، بكل دوالها وتوقيعاتها من المصدر نفسه.',
        'كل مثال تحته جُرّب في هذه النسخة: تشغيلًا إن كان لا يحتاج خدمة خارجية، وفحصًا إن احتاج.',
        'لا تبحث عن دالة خارج هذا القسم: إن لم تكن هنا فهي غير موجودة.',
        '',
        libs,
        '',
        '## ٦. أوامر المترجم',
        '',
        'المترجم أداة واحدة اسمها `tibyan`. هذه أوامرها كما تطبعها `tibyan --help` نفسها:',
        '',
        cmds,
        '',
        '- `run` و`build` يحتاجان مترجم C (`cc` أو `gcc` أو `clang`) لأنهما يترجمان إلى C ثم يبنيانه.',
        '  لا يوجد تفسير مباشر: إن لم يكن المترجم مثبتًا فالخطأ يسمّيه ويطلب تثبيته أو `--cc`.',
        '- `check` و`fmt` و`doc` و`lsp` لا تحتاج مترجم C.',
        '- `--cc <مترجم>` يختار مترجم C غير الافتراضي، و`--target windows` يبني لويندوز عبر mingw أو zig.',
        '- `--emit-c <ملف.c>` يحفظ C المولّد لقراءته عند تشخيص خطأ بناء.',
        '- `tibyan test [مجلد]` يشغّل ملفات `*.اختبار.tbn` ويطبع تقريرًا عربيًا.',
        '',
        '## ٧. قواعد اللغة كاملة',
        '',
        'كل قاعدة هنا بمثال جرى تشغيله عند توليد هذا الملف، فما تراه يعمل الآن.',
        '',
        rules,
        '',
        '## ٨. الأخطاء الشائعة — كل واحد منها جُرّب وفشل بالرسالة المكتوبة',
        '',
        traps,
        '',
        '## ٩. وصفات: مهمة كاملة جاهزة',
        '',
        recipes,
        '',
        END,
    ]
    return '\n'.join(blocks), stats


def main():
    text, stats = build()
    check = '--check' in sys.argv[1:]

    if not os.path.exists(DOC):
        raise SystemExit('FAIL - لا يوجد %s' % DOC)
    current = io.open(DOC, encoding='utf-8').read()
    if BEGIN not in current or END not in current:
        raise SystemExit('FAIL - علامتا التوليد غير موجودتين في %s' % DOC)
    head, rest = current.split(BEGIN, 1)
    _old, tail = rest.split(END, 1)
    fresh = head + text + tail

    summary = ('%d كلمة محجوزة، %d نوعًا، %d دالة في الجدول المختصر، %d مكتبة فيها %d دالة، '
               '%d أمر مترجم، %d قاعدة لغة، %d خطأ شائع، %d وصفة'
               % (stats['words'], stats['types'], stats['funcs'], stats['libs'], stats['libfns'],
                  stats['cmds'], stats['rules'], stats['traps'], stats['recipes']))

    if check:
        problems = []
        if fresh != current:
            problems.append('AGENTS.md لا يطابق المصدر: شغّل python3 tools/gen_agents_md.py')
        # التكرار ممنوع في جدول «أهم الدوال» وحده؛ الجداول الكاملة تكرر
        # الدالة عمدًا لأن الدالة قد تكون في أكثر من مكتبة (نوم ونوم_وقت).
        if '## ٤.' in current and '## ٥.' in current:
            brief = current.split('## ٤.', 1)[1].split('## ٥.', 1)[0]
            rows = re.findall(r'^\| `([^`(]+)\(', brief, re.M)
            if len(rows) != len(set(rows)):
                problems.append('أسماء مكرّرة في جدول أهم الدوال')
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
        print('ok - AGENTS.md مطابق للمصدر (%s)، ونسخة VS Code مطابقة' % summary)
        print('---')
        print('passed: 1, failed: 0')
        return 0

    io.open(DOC, 'w', encoding='utf-8').write(fresh)
    os.makedirs(os.path.dirname(COPY), exist_ok=True)
    io.open(COPY, 'w', encoding='utf-8').write(fresh)
    print('كُتب %s و%s: %s' % (DOC, COPY, summary))
    return 0


if __name__ == '__main__':
    sys.exit(main())
