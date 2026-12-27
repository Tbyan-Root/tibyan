#!/usr/bin/env python3
"""يولّد عينات PDF صغيرة لاختبارات بي_دي_إف: مرشحات LZW وASCII85 وRunLength،
ومرشح مجهول، وجدول بخليتين، وسطر مختلط (عربي + أرقام + أقواس) بخط ToUnicode."""
import os, sys, zlib

def lzw(data):
    d = {bytes([i]): i for i in range(256)}
    out, bits, nxt, w = bytearray(), [], 258, 9
    def emit(code):
        bits.extend((code >> (w - 1 - i)) & 1 for i in range(w))
    emit(256)
    cur = b""
    for ch in data:
        nc = cur + bytes([ch])
        if nc in d:
            cur = nc
        else:
            emit(d[cur]); d[nc] = nxt; nxt += 1
            if nxt + 1 > (1 << w) and w < 12:
                w += 1
            cur = bytes([ch])
    if cur:
        emit(d[cur])
    emit(257)
    for i in range(0, len(bits), 8):
        b = 0
        for bit in bits[i:i+8]:
            b = (b << 1) | bit
        b <<= (8 - len(bits[i:i+8]))
        out.append(b)
    return bytes(out)

def a85(data):
    out = bytearray()
    for i in range(0, len(data), 4):
        chunk = data[i:i+4]
        pad = 4 - len(chunk)
        chunk = chunk + b"\0" * pad
        v = int.from_bytes(chunk, "big")
        if v == 0 and pad == 0:
            out += b"z"; continue
        digits = []
        for _ in range(5):
            digits.append(v % 85); v //= 85
        out += bytes(33 + d for d in reversed(digits))[:5 - pad]
    return bytes(out) + b"~>"

def rl(data):
    out = bytearray()
    i = 0
    while i < len(data):
        chunk = data[i:i+128]
        out.append(len(chunk) - 1); out += chunk; i += 128
    out.append(128)
    return bytes(out)

def pdf(objs):
    out = bytearray(b"%PDF-1.4\n")
    offs = []
    for n, body in enumerate(objs, 1):
        offs.append(len(out))
        out += b"%d 0 obj\n" % n + body + b"\nendobj\n"
    x = len(out)
    out += b"xref\n0 %d\n0000000000 65535 f \n" % (len(objs) + 1)
    for o in offs:
        out += b"%010d 00000 n \n" % o
    out += b"trailer\n<< /Size %d /Root 1 0 R >>\nstartxref\n%d\n%%%%EOF\n" % (len(objs) + 1, x)
    return bytes(out)

def stream(data, extra=b""):
    return b"<< /Length %d %s>>\nstream\n" % (len(data), extra) + data + b"\nendstream"

ENCODERS = {b"LZWDecode": lzw, b"ASCII85Decode": a85, b"RunLengthDecode": rl}

def simple(text, filt, extra=b"", font=b"/F1"):
    content = ("BT /F1 18 Tf 40 700 Td (%s) Tj ET" % text).encode()
    # البيانات تُرمَّز بالمرشح فعلًا: العينة بلا ترميز لا تختبر فكًّا
    enc = ENCODERS[filt](content) if filt in ENCODERS else content
    body = stream(enc, (b"/Filter /%s " % filt) + extra if filt else b"")
    return [
        b"<< /Type /Catalog /Pages 2 0 R >>",
        b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] /Resources << /Font << /F1 5 0 R >> >> /Contents 4 0 R >>",
        body,
        b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>",
    ]

def arabic_mixed():
    # خط CID وهمي بلا برنامج خط: مكتبتنا تقرأ ToUnicode والعروض فقط
    cmap = (b"/CIDInit /ProcSet findresource begin 12 dict begin begincmap\n"
            b"1 begincodespacerange <0000> <FFFF> endcodespacerange\n"
            b"6 beginbfchar\n<0001> <0031>\n<0002> <0032>\n<0003> <0661>\n"
            b"<0004> <0665>\n<0005> <0628>\n<0006> <0645>\nendbfchar\n"
            b"endcmap CMapName currentdict /CMap defineresource pop end end")
    # السطر بصريًا: ")" "5" "1" "(" ثم كلمة عربية مقلوبة (م ب) ثم "[" "2" "]"
    content = (b"BT /F2 20 Tf 300 700 Td <0005> Tj <0006> Tj ET\n"
               b"BT /F2 20 Tf 200 700 Td <0002> Tj ET\n"
               b"BT /F1 20 Tf 120 700 Td [(] Tj ET\n")
    return [
        b"<< /Type /Catalog /Pages 2 0 R >>",
        b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] /Resources << /Font << /F1 5 0 R /F2 6 0 R >> >> /Contents 4 0 R >>",
        stream(content),
        b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>",
        b"<< /Type /Font /Subtype /Type0 /BaseFont /Fake /Encoding /Identity-H "
        b"/DescendantFonts [7 0 R] /ToUnicode 8 0 R >>",
        b"<< /Type /Font /Subtype /CIDFontType2 /BaseFont /Fake /CIDSystemInfo << /Registry (Adobe) /Ordering (Identity) /Supplement 0 >> /DW 1000 >>",
        stream(cmap),
    ]

def table():
    # خليتان بعيدتان أفقيًا في سطر واحد: يجب أن تخرج كل خلية في سطر
    content = (b"BT /F1 14 Tf 40 700 Td (Cell one) Tj ET\n"
               b"BT /F1 14 Tf 230 700 Td (Cell two) Tj ET\n"
               b"BT /F1 14 Tf 420 700 Td (Cell three) Tj ET\n")
    return [
        b"<< /Type /Catalog /Pages 2 0 R >>",
        b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] /Resources << /Font << /F1 5 0 R >> >> /Contents 4 0 R >>",
        stream(content),
        b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>",
    ]

def write(path, objs):
    open(path, "wb").write(pdf(objs))

def main(d):
    os.makedirs(d, exist_ok=True)
    write(os.path.join(d, "lzw.pdf"), simple("LZW filter works", b"LZWDecode"))
    write(os.path.join(d, "a85.pdf"), simple("ASCII85 filter works", b"ASCII85Decode"))
    write(os.path.join(d, "rl.pdf"), simple("RunLength filter works", b"RunLengthDecode"))
    write(os.path.join(d, "unk.pdf"), simple("unknown filter", b"FooDecode"))
    write(os.path.join(d, "table.pdf"), table())
    write(os.path.join(d, "mixed.pdf"), arabic_mixed())
    print("fixtures written to", d)

if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "tests/samples")
