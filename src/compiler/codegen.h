#ifndef PSCM_CODEGEN_H
#define PSCM_CODEGEN_H

#include "parser.h"
#include "module_image.h"
#include <stdio.h>

// Variable binding
typedef struct binding {
    char *name;
    char *c_name;        // C variable name
    int is_param;        // Is a function parameter
    int closure_idx;     // Index in closure if captured (-1 if not)
    struct binding *next;
} binding_t;

// Environment (scope)
typedef struct env {
    binding_t *bindings;
    struct env *parent;
} env_t;

// Lambda info for code generation
typedef struct lambda_info {
    int id;
    char *c_func_name;
    ast_node_t *ast;         // Original lambda AST (for lookup)
    ast_node_t *params;      // Parameter list
    ast_node_t *body;        // Body expressions
    ast_node_t *clauses;     // case-lambda clauses, NULL for an ordinary lambda
    char **free_vars;        // Names of free variables
    size_t num_free;
    struct lambda_info *next;
} lambda_info_t;

// Top-level definition
typedef struct toplevel_def {
    char *name;
    char *c_name;
    struct toplevel_def *next;
} toplevel_def_t;

typedef struct {
    FILE *out;
    FILE *func_out;          // Buffer for function definitions
    int temp_counter;
    int lambda_counter;
    uint64_t evaluator_imports;
    const module_image_t *modules;
    struct macro_env *repl_scope;
    int cont_counter;        // Counter for continuation closures
    int indent;
    int had_error;
    char error_message[512];
    const char *filename;    // Source filename for error messages
    env_t *env;              // Current environment
    lambda_info_t *lambdas;  // Collected lambdas
    toplevel_def_t *globals; // Top-level definitions
    int in_lambda;           // Are we compiling a lambda body?
    lambda_info_t *current_lambda; // Current lambda being compiled
    int in_tail_position;    // CPS: is current expr in tail position?
} codegen_t;

int codegen_uses_evaluator(const char *name);
void codegen_destroy(codegen_t *cg);
void codegen_init(codegen_t *cg, FILE *out, const char *filename);
void codegen_emit_program(codegen_t *cg, ast_node_t **exprs, size_t count);

// Environment management
env_t *env_create(env_t *parent);
void env_free(env_t *env);
void env_add(env_t *env, const char *name, const char *c_name, int is_param, int closure_idx);
binding_t *env_lookup(env_t *env, const char *name);

#endif // PSCM_CODEGEN_H
