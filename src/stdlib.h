#ifndef TIBYAN_STDLIB_H
#define TIBYAN_STDLIB_H
#include "ast.h"
#include <stddef.h>

/* Built-in standard-library function (implemented in the generated C runtime). */
typedef struct {
    const char *lib;    /* library imported with استورد "lib"; NULL = always available */
    const char *name;   /* Arabic name in Tibyan */
    const char *csym;   /* C symbol in generated runtime */
    Type ret;
    Type params[6];
    int nparams;
} Builtin;

bool tibyan_is_stdlib(const char *name);
/* جدول الدوال القياسية كاملًا، لخادم اللغة (إكمال ووثائق) */
size_t tibyan_builtin_total(void);
const Builtin *tibyan_builtin_index(size_t i);
const Builtin *tibyan_find_builtin(Program *prog, const char *name);
/* اسم الوحدة التي فيها دالة قياسية بهذا الاسم، أو NULL لو الاسم غير قياسي.
   تُستعمل في رسالة «دالة غير معرّفة» لتقول الوحدة المطلوبة بدل تخمين السبب. */
const char *tibyan_builtin_lib_of(const char *name);
/* أقرب اسم قياسي إلى هذا الاسم (لـ«هل تقصد»)، أو NULL إن لم يوجد قريب.
   *lib يستقبل وحدة الدالة المقترحة، أو NULL إن كانت متاحة دائمًا. */
const char *tibyan_builtin_nearest(const char *name, const char **lib);

#endif
