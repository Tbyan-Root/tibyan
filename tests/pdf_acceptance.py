import subprocess, sys, re, difflib, unicodedata
CTRL = dict.fromkeys(map(ord, "\u200e\u200f\u202a\u202b\u202c\u202d\u202e\u2066\u2067\u2068\u2069"), None)
PAIRS = str.maketrans({"[": "‹", "]": "‹", "(": "‹", ")": "‹", "{": "‹", "}": "‹", "«": "‹", "»": "‹"})
def norm(s):
    s = s.translate(CTRL).replace("\u00ad", "")
    s = unicodedata.normalize("NFKC", s)
    s = re.sub(r"[ \t]+", " ", s); s = re.sub(r"\n+", "\n", s)
    return s.strip()
def fair(s):
    # توحيد الطرفين: الأقواس في pdftotext تُرسم معكوسة حسب الاتجاه، وموضع
    # المسافة حول علامة الترقيم يتبع الرسم. نوحّد الاثنين حتى لا يقيس الرقم
    # عيبًا في مرجع المقارنة نفسه.
    s = norm(s).translate(PAIRS)
    s = re.sub(r"\s*([.,:;!?،؛])\s*", r"\1", s)
    return s
def pages_of(t): return re.split(r"--- صفحة [0-9\u0660-\u0669]+ ---\n", t)[1:]
def score(a, b, f):
    return difflib.SequenceMatcher(None, f(a), f(b)).ratio() if (a or b) else 1.0
def run(pdf, ext, label):
    ours = pages_of(open(ext, encoding="utf-8").read())
    raw, fai = [], []
    for i, page in enumerate(ours, 1):
        ref = subprocess.run(["pdftotext","-f",str(i),"-l",str(i),pdf,"-"],capture_output=True).stdout.decode("utf-8","replace")
        raw.append((i, score(page, ref, norm))); fai.append((i, score(page, ref, fair)))
    def stats(rows):
        avg = sum(r for _, r in rows)/len(rows)
        return avg, sum(1 for _, r in rows if r >= 0.90), sum(1 for _, r in rows if r < 0.60)
    ra, rg, rb = stats(raw); fa, fg, fb = stats(fai)
    print("%-6s n=%2d | خام %.3f (≥0.90: %d، <0.60: %d) | موحّد %.3f (≥0.90: %d، <0.60: %d)"
          % (label, len(raw), ra, rg, rb, fa, fg, fb))
    print("   خام:", " ".join("%d:%.2f" % (i, r) for i, r in raw))
    print("   موحّد:", " ".join("%d:%.2f" % (i, r) for i, r in fai))
if __name__ == "__main__":
    for arg in sys.argv[1:]:
        pdf, ext, label = arg.split(":")
        run(pdf, ext, label)
