#ifndef TIBYAN_TYPECHECK_H
#define TIBYAN_TYPECHECK_H
#include "ast.h"
void typecheck_program(Program *prog);
Func *find_func(Program *prog, const char *name);
#endif
