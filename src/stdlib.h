#ifndef TIBYAN_STDLIB_H
#define TIBYAN_STDLIB_H
#include "ast.h"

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
const Builtin *tibyan_find_builtin(Program *prog, const char *name);

#endif
