#ifndef TIBYAN_CODEGEN_H
#define TIBYAN_CODEGEN_H
#include "ast.h"
#include <stdio.h>
#include <stdbool.h>
/* هل يحتاج البرنامج ربط مكتبة SQLite في النظام؟ */
extern bool tbn_needs_sqlite;
/* هل يحتاج البرنامج ربط pthread؟ */
extern bool tbn_needs_threads;
/* هل يحتاج البرنامج ربط zlib؟ */
extern bool tbn_needs_zlib;
/* هل يحتاج البرنامج ربط libtesseract؟ */
extern bool tbn_needs_tesseract;
/* هل يحتاج البرنامج ربط OpenSSL؟ (مكتبة شبكة: https وخادم TLS) */
extern bool tbn_needs_ssl;
void codegen_program(Program *prog, FILE *out);
char *mangle_name(const char *name);
#endif
