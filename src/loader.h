#ifndef TIBYAN_LOADER_H
#define TIBYAN_LOADER_H
#include "ast.h"
Program *load_program(const char *path);
void tibyan_merge_program(Program *dst, Program *src);
void tibyan_inject_lib(Program *prog, const char *module);
char *read_entire_file(const char *path, const char *err_file, int err_line);
#endif
