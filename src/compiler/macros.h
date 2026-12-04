#ifndef PSCM_MACROS_H
#define PSCM_MACROS_H

#include <stdio.h>
#include "parser.h"
#include "module_image.h"

typedef struct macro_env macro_env_t;

typedef struct compiler_modules compiler_modules_t;
compiler_modules_t *compiler_modules_create(macro_env_t *root, const char *filename,
                                           char **paths, size_t path_count);
const module_image_t *compiler_module_images(const compiler_modules_t *modules);
void compiler_modules_destroy(compiler_modules_t *modules);
ast_node_t **compiler_expand_program(compiler_modules_t *modules, ast_node_t **forms,
                                     size_t count, size_t *expanded, char **error);
macro_env_t *macro_env_create(const char *filename);
void macro_print_imports(const macro_env_t *env, FILE *out);
void macro_env_free(macro_env_t *env);
int macro_parse_define_syntax(macro_env_t *env, ast_node_t *form, char **error);
int is_define_syntax(ast_node_t *form);
ast_node_t *macro_expand(macro_env_t *env, ast_node_t *expr, char **error);
ast_node_t **macro_expand_toplevel(macro_env_t *env, ast_node_t **forms,
                                    size_t count, size_t *out_count, char **error);
#endif
