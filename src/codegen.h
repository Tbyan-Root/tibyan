#ifndef TIBYAN_CODEGEN_H
#define TIBYAN_CODEGEN_H
#include "ast.h"
#include <stdio.h>
void codegen_program(Program *prog, FILE *out);
char *mangle_name(const char *name);
#endif
