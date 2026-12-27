.DEFAULT_GOAL := all
CC ?= cc
CFLAGS ?= -std=c11 -Wall -Wextra -Werror -O2
VERSION := $(shell cat VERSION)
CFLAGS += -DTIBYAN_VERSION=\"$(VERSION)\"
SRC := src/lexer.c src/parser.c src/typecheck.c src/codegen.c src/loader.c src/stdlib.c src/editor.c src/tools.c src/diag.c src/lsp.c src/main.c
HDR := src/ast.h src/lexer.h src/parser.h src/typecheck.h src/codegen.h src/loader.h src/stdlib.h src/stdlib_tibyan.h src/runtime_text.h src/runtime_sqlite_text.h src/runtime_threads_text.h src/runtime_pdf_text.h src/runtime_png_text.h src/runtime_ocr_text.h src/runtime_tls_text.h src/editor.h src/tools.h src/diag.h src/lsp.h src/version.h
PREFIX ?= /usr/local
DESTDIR ?=
BINDIR := $(DESTDIR)$(PREFIX)/bin
MANDIR := $(DESTDIR)$(PREFIX)/share/man/man1

tools/gen_runtime: tools/gen_runtime.c
	$(CC) $(CFLAGS) -o $@ $<

src/runtime_text.h: src/runtime_template.c tools/gen_runtime
	./tools/gen_runtime src/runtime_template.c src/runtime_text.h

src/runtime_sqlite_text.h: src/runtime_sqlite.c tools/gen_runtime
	./tools/gen_runtime src/runtime_sqlite.c src/runtime_sqlite_text.h RUNTIME_SQLITE

src/runtime_threads_text.h: src/runtime_threads.c tools/gen_runtime
	./tools/gen_runtime src/runtime_threads.c src/runtime_threads_text.h RUNTIME_THREADS

src/runtime_pdf_text.h: src/runtime_pdf.c tools/gen_runtime
	./tools/gen_runtime src/runtime_pdf.c src/runtime_pdf_text.h RUNTIME_PDF

src/runtime_png_text.h: src/runtime_png.c tools/gen_runtime
	./tools/gen_runtime src/runtime_png.c src/runtime_png_text.h RUNTIME_PNG

src/runtime_ocr_text.h: src/runtime_ocr.c tools/gen_runtime
	./tools/gen_runtime src/runtime_ocr.c src/runtime_ocr_text.h RUNTIME_OCR

src/runtime_tls_text.h: src/runtime_tls.c tools/gen_runtime
	./tools/gen_runtime src/runtime_tls.c src/runtime_tls_text.h RUNTIME_TLS

# version.h مولّد من VERSION وقت البناء، لا ملف مصدر يُنسى رفعه فيكسر clone نظيفًا
src/version.h: VERSION
	printf '#ifndef TIBYAN_VERSION_H\n#define TIBYAN_VERSION_H\n#ifndef TIBYAN_VERSION\n#define TIBYAN_VERSION "%s"\n#endif\n#endif\n' "$$(cat VERSION)" > $@

all: tibyan

tibyan: $(SRC) $(HDR) VERSION
	$(CC) $(CFLAGS) -o $@ $(SRC) -lm

# اختبارات إضافة VS Code: تعمل بلا VS Code (vscode مزيّف)، وتُتخطى بلا node
editor-extension-test:
	@if command -v node >/dev/null 2>&1; then node editor/vscode/test/run_tests.js; \
	 else echo "skip - إضافة VS Code (لا node)"; fi

editor-test: src/editor.c src/lexer.c src/loader.c src/stdlib.c src/parser.c src/diag.c $(HDR)
	$(CC) $(CFLAGS) -DTIBYAN_EDITOR_TEST -o $@ src/editor.c src/lexer.c src/loader.c src/stdlib.c src/parser.c src/diag.c -lm

test: tibyan editor-test playground/playground
	./editor-test
	@$(MAKE) --no-print-directory editor-extension-test
	sh tests/run_tests.sh ./tibyan
	sh tests/language_surface_test.sh ./tibyan
	sh tests/packages_test.sh ./tibyan
	sh tests/ocr_test.sh ./tibyan
	sh tests/net_tls_test.sh ./tibyan
	sh tests/web_layer_test.sh ./tibyan
	sh tests/websocket_test.sh ./tibyan
	sh tests/connect_layer_test.sh ./tibyan
	sh tests/lsp_test.sh ./tibyan
	sh مشاريع/اختبار_المشاريع.sh ./tibyan
	@if command -v python3 >/dev/null 2>&1; then python3 tools/check_reference.py; \
	 else echo "skip - مرجع الدوال (لا python3)"; fi
	@if command -v python3 >/dev/null 2>&1; then python3 tools/gen_agents_md.py --check; \
	 else echo "skip - AGENTS.md (لا python3)"; fi
	sh tests/playground_test.sh ./tibyan
	./tibyan test tests
	sh tests/test_command_test.sh ./tibyan


# ---- بلاي جراوند: خادم محلي يشغّل المترجم الحقيقي ----

# قائمة كلمات البلاي جراوند، مولّدة من المصدر حتى تبقى مطابقة للغة
playground/words.json: src/lexer.c src/stdlib.c src/stdlib_tibyan.h playground/gen_words.sh
	sh playground/gen_words.sh $@

playground/playground: playground/server.c playground/words.json
	$(CC) $(CFLAGS) -o $@ $<

playground: tibyan playground/playground
	@echo "بلاي جراوند تبيان على http://127.0.0.1:8787"
	@( sleep 1; if command -v xdg-open >/dev/null 2>&1; then xdg-open http://127.0.0.1:8787 >/dev/null 2>&1 || true; \
	   elif command -v open >/dev/null 2>&1; then open http://127.0.0.1:8787 >/dev/null 2>&1 || true; fi ) &
	./playground/playground --root . --tibyan ./tibyan --port 8787

.PHONY: playground


install: tibyan man/tibyan.1
	install -d $(BINDIR) $(MANDIR)
	install -m 0755 tibyan $(BINDIR)/tibyan
	install -m 0644 man/tibyan.1 $(MANDIR)/tibyan.1
	@echo "ثُبّت tibyan $(VERSION) في $(BINDIR) وصفحة الدليل في $(MANDIR)"

uninstall:
	rm -f $(BINDIR)/tibyan $(MANDIR)/tibyan.1

# حزمة إصدار: ثنائي لينكس x86-64 + مصدر + دليل + سكربت تثبيت + بصمات.
# ثنائي ويندوز يُبنى إن وُجد zig أو mingw، وإلا يُعلَن غيابه صراحة.
release: tibyan
	sh tools/make_release.sh $(VERSION)

clean:
	rm -f tibyan editor-test tools/gen_runtime src/runtime_text.h src/runtime_sqlite_text.h src/runtime_threads_text.h src/runtime_pdf_text.h src/runtime_png_text.h src/runtime_ocr_text.h src/runtime_tls_text.h src/version.h

.PHONY: all test install uninstall release clean editor-extension-test
