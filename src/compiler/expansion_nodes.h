#ifndef PSCM_EXPANSION_NODES_H
#define PSCM_EXPANSION_NODES_H
#include "macros.h"

ast_node_t *macro_node(macro_env_t *env, ast_node_t *source);
ast_node_t *macro_pair(macro_env_t *env, ast_node_t *source, ast_node_t *car, ast_node_t *cdr);
ast_node_t *macro_keyword(macro_env_t *env, ast_node_t *source, char *name);
ast_node_t *macro_temp(macro_env_t *env, ast_node_t *source);
void macro_require_imports(macro_env_t *env);
void macro_import_binding(macro_env_t *env, const char *name, const char *origin);
void macro_set_library_query(macro_env_t *env, int (*available)(void *, ast_node_t *), void *context);
macro_env_t *macro_library_scope(macro_env_t *root, const char *filename);
void macro_alias(macro_env_t *dest, const char *external, macro_env_t *source, const char *internal);
typedef void (*macro_export_fn)(void *context, const char *name, ast_node_t *variable, ast_node_t *rules);
void macro_defined_names(macro_env_t *scope, macro_export_fn visit, void *context);
#endif
