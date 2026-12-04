#ifndef PSCM_LIBRARY_H
#define PSCM_LIBRARY_H
#include "parser.h"

int is_define_library(ast_node_t *form);
int is_builtin_library(char **name, size_t count);
int compiler_standard_identifier(const char *id);

#endif
