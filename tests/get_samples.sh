#!/bin/sh
# ينزّل عينات القبول الحقيقية إلى tests/samples. المستودع لا يحمل ملفات PDF
# كبيرة؛ الاختبارات تتخطى العينات الغائبة بلا فشل.
set -e
cd "$(dirname "$0")/samples"
curl -sL -o ar.pdf "https://ar.wikipedia.org/api/rest_v1/page/pdf/%D9%85%D8%B5%D8%B1"
curl -sL -o un.pdf "https://hrlibrary.law.umn.edu/arabic/CESCR99.pdf"
ls -l ar.pdf un.pdf
