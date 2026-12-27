#!/usr/bin/env python3
"""يولّد عينة اختبار OCR: ورقة فاتورة صغيرة بنص عربي وإنجليزي.

العينة مولّدة لا مصوّرة: لا تحمل بيانات أحد، وحجمها صغير، وتصلح للاختبار الآلي.
الاستخدام: python3 tools/gen_ocr_sample.py
يكتب: tests/ocr/عينة-فاتورة.png (RGB) و tests/ocr/عينة-فاتورة.pgm (رمادي)
"""
import glob
from PIL import Image, ImageDraw, ImageFont

AR = (glob.glob('/usr/share/fonts/truetype/noto/NotoSansArabic-Regular.ttf') or
      glob.glob('/usr/share/fonts/truetype/noto/NotoSansArabic-*.ttf') or
      glob.glob('/usr/share/fonts/truetype/**/*Arabic*.ttf', recursive=True))
LAT = (glob.glob('/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf') or
       glob.glob('/usr/share/fonts/truetype/**/DejaVuSans.ttf', recursive=True))

W, H = 900, 170
img = Image.new('RGB', (W, H), 'white')
d = ImageDraw.Draw(img)
ar_big = ImageFont.truetype(AR[0], 40)
ar = ImageFont.truetype(AR[0], 34)
lat = ImageFont.truetype(LAT[0], 32) if LAT else ar

def right(text, y, font, fill='black'):
    w = d.textlength(text, font=font)
    d.text((W - 60 - w, y), text, font=font, fill=fill)

right('فاتورة رقم 1234', 20, ar_big)
right('شركة النور للتجارة', 85, ar)
d.text((40, 100), 'TOTAL 250 EGP', font=lat, fill='black')

img.save('tests/ocr/عينة-فاتورة.png', optimize=True)
img.convert('L').save('tests/ocr/عينة-فاتورة.pgm')
print('wrote tests/ocr/عينة-فاتورة.png and .pgm')
