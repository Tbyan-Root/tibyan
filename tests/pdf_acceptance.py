import subprocess, sys, re, difflib, unicodedata

CTRL = dict.fromkeys(map(ord, "\u200e\u200f\u202a\u202b\u202c\u202d\u202e\u2066\u2067\u2068\u2069"), None)


def norm(s):
    s = s.translate(CTRL).replace("\u00ad", "")
    # كلا الطرفين إلى حروف أصلية: pdftotext يبقي أشكال العرض، ومكتبتنا تحوّلها
    s = unicodedata.normalize("NFKC", s)
    s = re.sub(r"[ \t]+", " ", s)
    s = re.sub(r"\n+", "\n", s)
    return s.strip()


def pages_of(txt):
    parts = re.split(r"--- صفحة \d+ ---\n", txt)
    return parts[1:]


def main(pdf, extracted, label):
    ours = pages_of(open(extracted, encoding="utf-8").read())
    rows = []
    for i, page in enumerate(ours, 1):
        ref = subprocess.run(["pdftotext", "-f", str(i), "-l", str(i), pdf, "-"],
                             capture_output=True).stdout.decode("utf-8", "replace")
        a, b = norm(page), norm(ref)
        r = difflib.SequenceMatcher(None, a, b).ratio() if (a or b) else 1.0
        rows.append((i, r, a, b))
    good = [r for _, r, _, _ in rows if r >= 0.90]
    mid = [r for _, r, _, _ in rows if 0.60 <= r < 0.90]
    bad = [r for _, r, _, _ in rows if r < 0.60]
    print("== %s: %d صفحة | ≥0.90: %d | 0.60–0.90: %d | <0.60: %d"
          % (label, len(rows), len(good), len(mid), len(bad)))
    avg = sum(r for _, r, _, _ in rows) / max(1, len(rows))
    print("   متوسط التشابه: %.3f" % avg)
    for i, r, a, b in rows[:3]:
        print("   صفحة %d: تشابه %.3f" % (i, r))
        print("     لنا:", " / ".join(a.split("\n")[:3])[:150])
        print("     pdftotext:", " / ".join(b.split("\n")[:3])[:150])
    worst = sorted(rows, key=lambda x: x[1])[:3]
    print("   أضعف الصفحات:", [(i, round(r, 2)) for i, r, _, _ in worst])


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2], sys.argv[3])
