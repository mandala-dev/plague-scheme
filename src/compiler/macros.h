#ifndef PSCM_MACROS_H
#define PSCM_MACROS_H

#include "parser.h"

typedef struct macro_env macro_env_t;

macro_env_t *macro_env_create(void);
void macro_env_free(macro_env_t *env);
int macro_parse_define_syntax(macro_env_t *env, ast_node_t *form, char **error);
int is_define_syntax(ast_node_t *form);
ast_node_t *macro_expand(macro_env_t *env, ast_node_t *expr, char **error);
ast_node_t **macro_expand_toplevel(macro_env_t *env, ast_node_t **forms,
                                    size_t count, size_t *out_count, char **error);
#endif
