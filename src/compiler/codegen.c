#include "codegen.h"
#include "memory.h"
#include <string.h>
#include <stdlib.h>

static void *xmalloc(size_t size) {
    void *p = malloc(size);
    if (!p) { fprintf(stderr, "Out of memory\n"); exit(1); }
    return p;
}

// Sanitize a Scheme name to be a valid C identifier
static char *sanitize_name(const char *name) {
    size_t len = strlen(name);
    char *result = xmalloc(len + 1);
    for (size_t i = 0; i < len; i++) {
        char c = name[i];
        if (c == '-') result[i] = '_';
        else if (c == '?') result[i] = 'p';
        else if (c == '!') result[i] = 'x';
        else if (c == '*') result[i] = 's';
        else if (c == '/') result[i] = 'd';
        else if (c == '<') result[i] = 'l';
        else if (c == '>') result[i] = 'g';
        else if (c == '=') result[i] = 'e';
        else result[i] = c;
    }
    result[len] = '\0';
    return result;
}

// Environment management
env_t *env_create(env_t *parent) {
    env_t *env = xmalloc(sizeof(env_t));
    env->bindings = NULL;
    env->parent = parent;
    return env;
}

void env_free(env_t *env) {
    binding_t *b = env->bindings;
    while (b) {
        binding_t *next = b->next;
        free(b->name);
        free(b->c_name);
        free(b);
        b = next;
    }
    free(env);
}

void env_add(env_t *env, const char *name, const char *c_name, int is_param, int closure_idx) {
    binding_t *b = xmalloc(sizeof(binding_t));
    b->name = compiler_strdup(name);
    b->c_name = compiler_strdup(c_name);
    b->is_param = is_param;
    b->closure_idx = closure_idx;
    b->next = env->bindings;
    env->bindings = b;
}

binding_t *env_lookup(env_t *env, const char *name) {
    while (env) {
        for (binding_t *b = env->bindings; b; b = b->next) {
            if (strcmp(b->name, name) == 0) return b;
        }
        env = env->parent;
    }
    return NULL;
}

// Check if variable is bound in environment
static int is_bound(env_t *env, const char *name) {
    return env_lookup(env, name) != NULL;
}

// Codegen initialization
void codegen_init(codegen_t *cg, FILE *out, const char *filename) {
    cg->out = out;
    cg->func_out = NULL;
    cg->temp_counter = 0;
    cg->lambda_counter = 0;
    cg->cont_counter = 0;
    cg->indent = 1;
    cg->had_error = 0;
    cg->error_message[0] = '\0';
    cg->filename = filename ? filename : "<unknown>";
    cg->env = env_create(NULL);
    cg->lambdas = NULL;
    cg->globals = NULL;
    cg->in_lambda = 0;
    cg->current_lambda = NULL;
    cg->in_tail_position = 0;
}

static void codegen_error(codegen_t *cg, const char *message, ast_node_t *node) {
    cg->had_error = 1;
    if (node) {
        snprintf(cg->error_message, sizeof(cg->error_message),
                 "%s:%d:%d: %s", cg->filename, node->line, node->column, message);
    } else {
        snprintf(cg->error_message, sizeof(cg->error_message), "%s: %s", cg->filename, message);
    }
}

static void emit_indent(codegen_t *cg) {
    FILE *out = cg->func_out ? cg->func_out : cg->out;
    for (int i = 0; i < cg->indent; i++) fprintf(out, "    ");
}

static char *new_temp(codegen_t *cg) {
    char *name = xmalloc(32);
    snprintf(name, 32, "_t%d", cg->temp_counter++);
    return name;
}

static int is_symbol_named(ast_node_t *node, const char *name) {
    if (!node || node->type != AST_SYMBOL) return 0;
    return strcmp(node->value.symbol.name, name) == 0;
}

// Primitives table (forward declaration for free var collection)
typedef struct {
    const char *scheme_name;
    const char *c_name;
    int min_args;
    int max_args;
    int is_variadic;
} primitive_t;

extern primitive_t primitives[];

// Forward declarations
static void emit_expr(codegen_t *cg, ast_node_t *expr, const char *result);
static void emit_expr_tail(codegen_t *cg, ast_node_t *expr, const char *result, int in_tail);
static void collect_free_vars(codegen_t *cg, ast_node_t *expr, env_t *bound, char ***vars, size_t *count, size_t *cap);

// Free variable collection
static void add_free_var(char ***vars, size_t *count, size_t *cap, const char *name) {
    // Check if already in list
    for (size_t i = 0; i < *count; i++) {
        if (strcmp((*vars)[i], name) == 0) return;
    }
    if (*count >= *cap) {
        *cap = (*cap == 0) ? 8 : (*cap * 2);
        *vars = realloc(*vars, *cap * sizeof(char *));
    }
    (*vars)[(*count)++] = compiler_strdup(name);
}

static void collect_free_vars(codegen_t *cg, ast_node_t *expr, env_t *bound, char ***vars, size_t *count, size_t *cap) {
    if (!expr) return;

    switch (expr->type) {
        case AST_SYMBOL: {
            const char *name = symbol_name(expr);
            // If not bound locally, it's a free variable (unless it's a primitive or global)
            if (!is_bound(bound, name)) {
                // Check if it's a primitive
                int is_prim = 0;
                for (int i = 0; primitives[i].scheme_name; i++) {
                    if (strcmp(primitives[i].scheme_name, name) == 0) {
                        is_prim = 1;
                        break;
                    }
                }
                // Check if it's a global
                int is_global = 0;
                for (toplevel_def_t *g = cg->globals; g; g = g->next) {
                    if (strcmp(g->name, name) == 0) {
                        is_global = 1;
                        break;
                    }
                }
                if (!is_prim && !is_global) {
                    add_free_var(vars, count, cap, name);
                }
            }
            break;
        }
        case AST_PAIR: {
            ast_node_t *first = ast_car(expr);
            if (first && first->type == AST_SYMBOL) {
                const char *name = symbol_name(first);
                if (strcmp(name, "quote") == 0) return;
                if (strcmp(name, "lambda") == 0) {
                    // Lambda introduces new bindings
                    ast_node_t *params = ast_car(ast_cdr(expr));
                    env_t *inner = env_create(bound);
                    while (ast_is_pair(params)) {
                        ast_node_t *p = ast_car(params);
                        if (p->type == AST_SYMBOL) {
                            env_add(inner, symbol_name(p), "", 1, -1);
                        }
                        params = ast_cdr(params);
                    }
                    // Collect from body
                    ast_node_t *body = ast_cdr(ast_cdr(expr));
                    while (ast_is_pair(body)) {
                        collect_free_vars(cg, ast_car(body), inner, vars, count, cap);
                        body = ast_cdr(body);
                    }
                    env_free(inner);
                    return;
                }
                if (strcmp(name, "let") == 0 || strcmp(name, "let*") == 0) {
                    ast_node_t *bindings = ast_car(ast_cdr(expr));
                    ast_node_t *body = ast_cdr(ast_cdr(expr));
                    env_t *inner = env_create(bound);

                    while (ast_is_pair(bindings)) {
                        ast_node_t *binding = ast_car(bindings);
                        ast_node_t *var = ast_car(binding);
                        ast_node_t *val = ast_car(ast_cdr(binding));

                        if (strcmp(name, "let") == 0) {
                            collect_free_vars(cg, val, bound, vars, count, cap);
                        } else {
                            collect_free_vars(cg, val, inner, vars, count, cap);
                        }
                        env_add(inner, symbol_name(var), "", 0, -1);
                        bindings = ast_cdr(bindings);
                    }
                    while (ast_is_pair(body)) {
                        collect_free_vars(cg, ast_car(body), inner, vars, count, cap);
                        body = ast_cdr(body);
                    }
                    env_free(inner);
                    return;
                }
                if (strcmp(name, "define") == 0) {
                    ast_node_t *rest = ast_cdr(expr);
                    ast_node_t *second = ast_car(rest);
                    if (second->type == AST_PAIR) {
                        // (define (name args...) body)
                        ast_node_t *params = ast_cdr(second);
                        env_t *inner = env_create(bound);
                        while (ast_is_pair(params)) {
                            ast_node_t *p = ast_car(params);
                            if (p->type == AST_SYMBOL) {
                                env_add(inner, symbol_name(p), "", 1, -1);
                            }
                            params = ast_cdr(params);
                        }
                        ast_node_t *body = ast_cdr(rest);
                        while (ast_is_pair(body)) {
                            collect_free_vars(cg, ast_car(body), inner, vars, count, cap);
                            body = ast_cdr(body);
                        }
                        env_free(inner);
                    } else {
                        collect_free_vars(cg, ast_car(ast_cdr(rest)), bound, vars, count, cap);
                    }
                    return;
                }
                // Handle other special forms - collect from subexpressions but don't add keyword as free var
                if (strcmp(name, "if") == 0) {
                    // (if test then else?)
                    collect_free_vars(cg, ast_car(ast_cdr(expr)), bound, vars, count, cap);  // test
                    collect_free_vars(cg, ast_car(ast_cdr(ast_cdr(expr))), bound, vars, count, cap);  // then
                    ast_node_t *else_part = ast_cdr(ast_cdr(ast_cdr(expr)));
                    if (!ast_is_nil(else_part)) {
                        collect_free_vars(cg, ast_car(else_part), bound, vars, count, cap);  // else
                    }
                    return;
                }
                if (strcmp(name, "begin") == 0 || strcmp(name, "and") == 0 || strcmp(name, "or") == 0) {
                    ast_node_t *body = ast_cdr(expr);
                    while (ast_is_pair(body)) {
                        collect_free_vars(cg, ast_car(body), bound, vars, count, cap);
                        body = ast_cdr(body);
                    }
                    return;
                }
                if (strcmp(name, "set!") == 0) {
                    // (set! var value) - collect from value, var is either bound or will error
                    collect_free_vars(cg, ast_car(ast_cdr(ast_cdr(expr))), bound, vars, count, cap);
                    return;
                }
                if (strcmp(name, "call/cc") == 0 || strcmp(name, "call-with-current-continuation") == 0) {
                    // (call/cc f) - collect from f
                    collect_free_vars(cg, ast_car(ast_cdr(expr)), bound, vars, count, cap);
                    return;
                }
                if (strcmp(name, "values") == 0) {
                    // (values v1 v2 ...) - collect from all value expressions
                    ast_node_t *a = ast_cdr(expr);
                    while (ast_is_pair(a)) {
                        collect_free_vars(cg, ast_car(a), bound, vars, count, cap);
                        a = ast_cdr(a);
                    }
                    return;
                }
                if (strcmp(name, "call-with-values") == 0) {
                    // (call-with-values producer consumer) - collect from both
                    collect_free_vars(cg, ast_car(ast_cdr(expr)), bound, vars, count, cap);
                    collect_free_vars(cg, ast_car(ast_cdr(ast_cdr(expr))), bound, vars, count, cap);
                    return;
                }
                if (strcmp(name, "letrec") == 0) {
                    ast_node_t *bindings = ast_car(ast_cdr(expr));
                    ast_node_t *body = ast_cdr(ast_cdr(expr));
                    env_t *inner = env_create(bound);
                    // All bindings are visible in all values and body
                    ast_node_t *b = bindings;
                    while (ast_is_pair(b)) {
                        ast_node_t *binding = ast_car(b);
                        ast_node_t *var = ast_car(binding);
                        env_add(inner, symbol_name(var), "", 0, -1);
                        b = ast_cdr(b);
                    }
                    b = bindings;
                    while (ast_is_pair(b)) {
                        ast_node_t *binding = ast_car(b);
                        ast_node_t *val = ast_car(ast_cdr(binding));
                        collect_free_vars(cg, val, inner, vars, count, cap);
                        b = ast_cdr(b);
                    }
                    while (ast_is_pair(body)) {
                        collect_free_vars(cg, ast_car(body), inner, vars, count, cap);
                        body = ast_cdr(body);
                    }
                    env_free(inner);
                    return;
                }
            }
            // Regular call - collect from all subexpressions
            ast_node_t *e = expr;
            while (ast_is_pair(e)) {
                collect_free_vars(cg, ast_car(e), bound, vars, count, cap);
                e = ast_cdr(e);
            }
            break;
        }
        default:
            break;
    }
}

// Primitives table definition
primitive_t primitives[] = {
    {"+", "scm_add_n", 0, -1, 1},
    {"-", "scm_sub_n", 1, -1, 1},
    {"*", "scm_mul_n", 0, -1, 1},
    {"/", "scm_div", 2, 2, 0},
    {"quotient", "scm_quotient", 2, 2, 0},
    {"remainder", "scm_remainder", 2, 2, 0},
    {"modulo", "scm_modulo", 2, 2, 0},
    {"=", "scm_num_eq", 2, 2, 0},
    {"<", "scm_num_lt", 2, 2, 0},
    {">", "scm_num_gt", 2, 2, 0},
    {"<=", "scm_num_le", 2, 2, 0},
    {">=", "scm_num_ge", 2, 2, 0},
    {"eq?", "scm_eq", 2, 2, 0},
    {"eqv?", "scm_eqv", 2, 2, 0},
    {"cons", "scm_cons", 2, 2, 0},
    {"car", "scm_car", 1, 1, 0},
    {"cdr", "scm_cdr", 1, 1, 0},
    {"set-car!", "scm_set_car", 2, 2, 0},
    {"set-cdr!", "scm_set_cdr", 2, 2, 0},
    {"pair?", "scm_pairp", 1, 1, 0},
    {"null?", "scm_nullp", 1, 1, 0},
    {"number?", "scm_numberp", 1, 1, 0},
    {"boolean?", "scm_booleanp", 1, 1, 0},
    {"symbol?", "scm_symbolp", 1, 1, 0},
    {"string?", "scm_stringp", 1, 1, 0},
    {"procedure?", "scm_procedurep", 1, 1, 0},
    {"list", "scm_list_n", 0, -1, 1},
    {"length", "scm_length", 1, 1, 0},
    {"append", "scm_append", 2, 2, 0},
    {"reverse", "scm_reverse", 1, 1, 0},
    {"display", "scm_display_port", 1, 2, 1},
    {"newline", "scm_newline_port", 0, 1, 1},
    {"not", "scm_not", 1, 1, 0},
    // Additional type predicates
    {"char?", "scm_charp", 1, 1, 0},
    {"vector?", "scm_vectorp", 1, 1, 0},
    // Numeric type predicates
    {"integer?", "scm_integerp", 1, 1, 0},
    {"real?", "scm_realp", 1, 1, 0},
    {"rational?", "scm_rationalp", 1, 1, 0},
    {"complex?", "scm_complexp", 1, 1, 0},
    {"exact?", "scm_exactp", 1, 1, 0},
    {"inexact?", "scm_inexactp", 1, 1, 0},
    // Numeric value predicates
    {"zero?", "scm_zerop", 1, 1, 0},
    {"positive?", "scm_positivep", 1, 1, 0},
    {"negative?", "scm_negativep", 1, 1, 0},
    {"odd?", "scm_oddp", 1, 1, 0},
    {"even?", "scm_evenp", 1, 1, 0},
    {"finite?", "scm_finitep", 1, 1, 0},
    {"infinite?", "scm_infinitep", 1, 1, 0},
    {"nan?", "scm_nanp", 1, 1, 0},
    // Math functions
    {"abs", "scm_abs", 1, 1, 0},
    {"max", "scm_max_n", 1, -1, 1},
    {"min", "scm_min_n", 1, -1, 1},
    {"floor", "scm_floor", 1, 1, 0},
    {"ceiling", "scm_ceiling", 1, 1, 0},
    {"truncate", "scm_truncate", 1, 1, 0},
    {"round", "scm_round", 1, 1, 0},
    {"gcd", "scm_gcd_n", 0, -1, 1},
    {"lcm", "scm_lcm_n", 0, -1, 1},
    {"sqrt", "scm_sqrt", 1, 1, 0},
    {"expt", "scm_expt", 2, 2, 0},
    {"exp", "scm_exp", 1, 1, 0},
    {"log", "scm_log", 1, 1, 0},
    {"sin", "scm_sin", 1, 1, 0},
    {"cos", "scm_cos", 1, 1, 0},
    {"tan", "scm_tan", 1, 1, 0},
    {"asin", "scm_asin", 1, 1, 0},
    {"acos", "scm_acos", 1, 1, 0},
    {"atan", "scm_atan", 1, 1, 0},
    // Rational operations
    {"numerator", "scm_numerator", 1, 1, 0},
    {"denominator", "scm_denominator", 1, 1, 0},
    // Complex operations
    {"real-part", "scm_real_part", 1, 1, 0},
    {"imag-part", "scm_imag_part", 1, 1, 0},
    {"make-rectangular", "scm_make_rectangular", 2, 2, 0},
    {"make-polar", "scm_make_polar", 2, 2, 0},
    {"magnitude", "scm_magnitude", 1, 1, 0},
    {"angle", "scm_angle", 1, 1, 0},
    // Exactness conversion
    {"exact->inexact", "scm_exact_to_inexact", 1, 1, 0},
    {"inexact->exact", "scm_inexact_to_exact", 1, 1, 0},
    // String operations
    {"string-length", "scm_string_length", 1, 1, 0},
    {"string-ref", "scm_string_ref", 2, 2, 0},
    {"string-set!", "scm_string_set", 3, 3, 0},
    {"string=?", "scm_string_eq", 2, 2, 0},
    {"string<?", "scm_string_lt", 2, 2, 0},
    {"string>?", "scm_string_gt", 2, 2, 0},
    {"string<=?", "scm_string_le", 2, 2, 0},
    {"string>=?", "scm_string_ge", 2, 2, 0},
    {"string-ci=?", "scm_string_ci_eq", 2, 2, 0},
    {"string-ci<?", "scm_string_ci_lt", 2, 2, 0},
    {"string-ci>?", "scm_string_ci_gt", 2, 2, 0},
    {"string-ci<=?", "scm_string_ci_le", 2, 2, 0},
    {"string-ci>=?", "scm_string_ci_ge", 2, 2, 0},
    {"substring", "scm_substring", 3, 3, 0},
    {"string-append", "scm_string_append_n", 0, -1, 1},
    {"string->list", "scm_string_to_list", 1, 1, 0},
    {"list->string", "scm_list_to_string", 1, 1, 0},
    {"string-copy", "scm_string_copy", 1, 1, 0},
    {"string-fill!", "scm_string_fill", 2, 2, 0},
    {"make-string", "scm_prim_make_string", 1, 2, 1},
    {"string", "scm_string_n", 0, -1, 1},
    // Character operations
    {"char=?", "scm_char_eq", 2, 2, 0},
    {"char<?", "scm_char_lt", 2, 2, 0},
    {"char>?", "scm_char_gt", 2, 2, 0},
    {"char<=?", "scm_char_le", 2, 2, 0},
    {"char>=?", "scm_char_ge", 2, 2, 0},
    {"char-ci=?", "scm_char_ci_eq", 2, 2, 0},
    {"char-ci<?", "scm_char_ci_lt", 2, 2, 0},
    {"char-ci>?", "scm_char_ci_gt", 2, 2, 0},
    {"char-ci<=?", "scm_char_ci_le", 2, 2, 0},
    {"char-ci>=?", "scm_char_ci_ge", 2, 2, 0},
    {"char-alphabetic?", "scm_char_alphabeticp", 1, 1, 0},
    {"char-numeric?", "scm_char_numericp", 1, 1, 0},
    {"char-whitespace?", "scm_char_whitespacep", 1, 1, 0},
    {"char-upper-case?", "scm_char_upper_casep", 1, 1, 0},
    {"char-lower-case?", "scm_char_lower_casep", 1, 1, 0},
    {"char-upcase", "scm_char_upcase", 1, 1, 0},
    {"char-downcase", "scm_char_downcase", 1, 1, 0},
    {"char->integer", "scm_char_to_integer", 1, 1, 0},
    {"integer->char", "scm_integer_to_char", 1, 1, 0},
    // Vector operations
    {"vector-length", "scm_vector_length", 1, 1, 0},
    {"vector-ref", "scm_vector_ref", 2, 2, 0},
    {"vector-set!", "scm_vector_set", 3, 3, 0},
    {"vector->list", "scm_vector_to_list", 1, 1, 0},
    {"list->vector", "scm_list_to_vector", 1, 1, 0},
    {"vector-copy", "scm_vector_copy", 1, 1, 0},
    {"vector-fill!", "scm_vector_fill", 2, 2, 0},
    {"make-vector", "scm_prim_make_vector", 1, 2, 1},
    {"vector", "scm_vector_n", 0, -1, 1},
    // Deep equality
    {"equal?", "scm_equal", 2, 2, 0},
    // List search operations
    {"memq", "scm_memq", 2, 2, 0},
    {"memv", "scm_memv", 2, 2, 0},
    {"member", "scm_member", 2, 2, 0},
    {"assq", "scm_assq", 2, 2, 0},
    {"assv", "scm_assv", 2, 2, 0},
    {"assoc", "scm_assoc", 2, 2, 0},
    // More list operations
    {"list-ref", "scm_list_ref", 2, 2, 0},
    {"list-tail", "scm_list_tail", 2, 2, 0},
    {"list?", "scm_listp", 1, 1, 0},
    // Conversion
    {"number->string", "scm_number_to_string", 1, 1, 0},
    {"string->number", "scm_string_to_number", 1, 1, 0},
    {"symbol->string", "scm_symbol_to_string", 1, 1, 0},
    {"string->symbol", "scm_string_to_symbol", 1, 1, 0},
    // Additional I/O
    {"write", "scm_write_port", 1, 2, 1},
    // Bytevector operations
    {"bytevector?", "scm_bytevectorp", 1, 1, 0},
    {"bytevector-length", "scm_bytevector_length", 1, 1, 0},
    {"bytevector-u8-ref", "scm_bytevector_u8_ref", 2, 2, 0},
    {"bytevector-u8-set!", "scm_bytevector_u8_set", 3, 3, 0},
    {"make-bytevector", "scm_prim_make_bytevector", 1, 2, 1},
    {"bytevector", "scm_bytevector_n", 0, -1, 1},
    {"bytevector-copy", "scm_bytevector_copy", 1, 1, 0},
    {"bytevector-append", "scm_bytevector_append_n", 0, -1, 1},
    {"make-comparator", "scm_make_comparator", 4, 4, 0},
    {"string-hash", "scm_string_hash", 1, 1, 0},
    {"make-hash-table", "scm_make_hash_table", 1, 1, 0},
    {"hash-table?", "scm_hash_tablep", 1, 1, 0},
    {"hash-table-ref/default", "scm_hash_table_ref_default", 3, 3, 0},
    {"hash-table-contains?", "scm_hash_table_contains", 2, 2, 0},
    {"hash-table-set!", "scm_hash_table_set", 1, -1, 1},
    {"hash-table-delete!", "scm_hash_table_delete", 1, -1, 1},
    {"utf8->string", "scm_utf8_to_string", 1, 1, 0},
    {"string->utf8", "scm_string_to_utf8", 1, 1, 0},
    // Port predicates
    {"port?", "scm_portp", 1, 1, 0},
    {"input-port?", "scm_input_portp", 1, 1, 0},
    {"output-port?", "scm_output_portp", 1, 1, 0},
    {"textual-port?", "scm_textual_portp", 1, 1, 0},
    {"binary-port?", "scm_binary_portp", 1, 1, 0},
    {"input-port-open?", "scm_input_port_openp", 1, 1, 0},
    {"output-port-open?", "scm_output_port_openp", 1, 1, 0},
    {"eof-object?", "scm_eof_objectp", 1, 1, 0},
    {"eof-object", "scm_eof_object", 0, 0, 0},
    // Current ports
    {"current-input-port", "scm_current_input_port", 0, 0, 0},
    {"current-output-port", "scm_current_output_port", 0, 0, 0},
    {"current-error-port", "scm_current_error_port", 0, 0, 0},
    // File ports
    {"open-input-file", "scm_open_input_file", 1, 1, 0},
    {"open-output-file", "scm_open_output_file", 1, 1, 0},
    {"close-port", "scm_close_port", 1, 1, 0},
    {"close-input-port", "scm_close_input_port", 1, 1, 0},
    {"close-output-port", "scm_close_output_port", 1, 1, 0},
    // Character I/O (variadic for optional port)
    {"read-char", "scm_read_char", 0, 1, 1},
    {"peek-char", "scm_peek_char", 0, 1, 1},
    {"write-char", "scm_write_char", 1, 2, 1},
    {"char-ready?", "scm_char_readyp", 0, 1, 1},
    {"read-line", "scm_read_line", 0, 1, 1},
    {"write-string", "scm_write_string", 1, 2, 1},
    {"flush-output-port", "scm_flush_output_port", 0, 1, 1},
    // Binary I/O
    {"read-u8", "scm_read_u8", 0, 1, 1},
    {"peek-u8", "scm_peek_u8", 0, 1, 1},
    {"write-u8", "scm_write_u8", 1, 2, 1},
    // Exception handling
    {"raise", "scm_raise", 1, 1, 0},
    {"raise-continuable", "scm_raise_continuable", 1, 1, 0},
    {"error", "scm_error_object", 1, -1, 1},
    {"error-object?", "scm_error_objectp", 1, 1, 0},
    {"error-object-message", "scm_error_message", 1, 1, 0},
    {"error-object-irritants", "scm_error_irritants", 1, 1, 0},
    {"with-exception-handler", "scm_with_exception_handler", 2, 2, 0},
    // Dynamic-wind
    {"dynamic-wind", "scm_dynamic_wind", 3, 3, 0},
    // Higher-order functions
    {"apply", "scm_apply", 2, -1, 1},
    {"map", "scm_map", 2, -1, 1},
    {"for-each", "scm_for_each", 2, -1, 1},
    {NULL, NULL, 0, 0, 0}
};

static primitive_t *find_primitive(const char *name) {
    for (int i = 0; primitives[i].scheme_name; i++) {
        if (strcmp(primitives[i].scheme_name, name) == 0)
            return &primitives[i];
    }
    return NULL;
}

// Emit quoted datum
static void emit_quoted_datum(codegen_t *cg, ast_node_t *datum, const char *result) {
    FILE *out = cg->func_out ? cg->func_out : cg->out;

    switch (datum->type) {
        case AST_NIL:
            emit_indent(cg); fprintf(out, "%s = SCM_NIL;\n", result);
            break;
        case AST_BOOLEAN:
            emit_indent(cg); fprintf(out, "%s = %s;\n", result, datum->value.boolean ? "SCM_TRUE" : "SCM_FALSE");
            break;
        case AST_FIXNUM:
            emit_indent(cg); fprintf(out, "%s = scm_from_fixnum(%lldLL);\n", result, (long long)datum->value.fixnum);
            break;
        case AST_FLONUM:
            emit_indent(cg); fprintf(out, "%s = scm_make_flonum(%a);\n", result, datum->value.flonum);
            break;
        case AST_RATIONAL:
            emit_indent(cg); fprintf(out, "%s = scm_make_rational(%lldLL, %lldLL);\n", result,
                    (long long)datum->value.rational.numerator, (long long)datum->value.rational.denominator);
            break;
        case AST_STRING:
            emit_indent(cg); fprintf(out, "%s = scm_make_string(\"%.*s\", %zu);\n", result,
                    (int)datum->value.string.length, datum->value.string.data, datum->value.string.length);
            break;
        case AST_SYMBOL:
            emit_indent(cg); fprintf(out, "%s = scm_intern(\"%.*s\", %zu);\n", result,
                    (int)datum->value.symbol.length, datum->value.symbol.name, datum->value.symbol.length);
            break;
        case AST_CHAR:
            emit_indent(cg); fprintf(out, "%s = scm_make_char(%u);\n", result, datum->value.character);
            break;
        case AST_PAIR: {
            char *car_t = new_temp(cg), *cdr_t = new_temp(cg);
            emit_indent(cg); fprintf(out, "scm_val %s, %s;\n", car_t, cdr_t);
            emit_quoted_datum(cg, datum->value.pair.car, car_t);
            emit_quoted_datum(cg, datum->value.pair.cdr, cdr_t);
            emit_indent(cg); fprintf(out, "%s = scm_cons(%s, %s);\n", result, car_t, cdr_t);
            free(car_t); free(cdr_t);
            break;
        }
        case AST_VECTOR: {
            emit_indent(cg); fprintf(out, "%s = scm_make_vector(%zu, SCM_VOID);\n", result, datum->value.vector.length);
            char *elem_t = new_temp(cg);
            emit_indent(cg); fprintf(out, "scm_val %s;\n", elem_t);
            for (size_t i = 0; i < datum->value.vector.length; i++) {
                emit_quoted_datum(cg, datum->value.vector.elements[i], elem_t);
                emit_indent(cg); fprintf(out, "((scm_vector_t *)scm_to_ptr(%s))->elements[%zu] = %s;\n", result, i, elem_t);
            }
            free(elem_t);
            break;
        }
        default:
            codegen_error(cg, "Unknown datum type in quote", datum);
    }
}

// Emit if expression
static void emit_if(codegen_t *cg, ast_node_t *expr, const char *result, int in_tail) {
    FILE *out = cg->func_out ? cg->func_out : cg->out;
    ast_node_t *rest = ast_cdr(expr);
    ast_node_t *test = ast_car(rest);
    ast_node_t *then_br = ast_car(ast_cdr(rest));
    ast_node_t *else_br = ast_is_nil(ast_cdr(ast_cdr(rest))) ? NULL : ast_car(ast_cdr(ast_cdr(rest)));

    char *test_t = new_temp(cg);
    emit_indent(cg); fprintf(out, "scm_val %s;\n", test_t);
    emit_expr(cg, test, test_t);  // Test is never in tail position
    emit_indent(cg); fprintf(out, "if (scm_is_truthy(%s)) {\n", test_t);
    cg->indent++;
    emit_expr_tail(cg, then_br, result, in_tail);  // Branches inherit tail position
    cg->indent--;
    emit_indent(cg); fprintf(out, "} else {\n");
    cg->indent++;
    if (else_br) emit_expr_tail(cg, else_br, result, in_tail);
    else { emit_indent(cg); fprintf(out, "%s = SCM_VOID;\n", result); }
    cg->indent--;
    emit_indent(cg); fprintf(out, "}\n");
    free(test_t);
}

// Emit lambda expression
static void emit_lambda(codegen_t *cg, ast_node_t *expr, const char *result) {
    FILE *out = cg->func_out ? cg->func_out : cg->out;

    // Look up existing lambda_info by AST pointer (created during scan phase)
    lambda_info_t *lam = NULL;
    for (lambda_info_t *l = cg->lambdas; l; l = l->next) {
        if (l->ast == expr) {
            lam = l;
            break;
        }
    }

    if (!lam) {
        codegen_error(cg, "Internal error: lambda not found in pre-scan", expr);
        return;
    }

    // Emit closure creation
    emit_indent(cg); fprintf(out, "%s = scm_make_closure(%s, %zu);\n", result, lam->c_func_name, lam->num_free);

    // Fill in captured variables
    for (size_t i = 0; i < lam->num_free; i++) {
        binding_t *b = env_lookup(cg->env, lam->free_vars[i]);
        if (b) {
            emit_indent(cg);
            fprintf(out, "((scm_closure_t *)scm_to_ptr(%s))->free_vars[%zu] = %s;\n",
                    result, i, b->c_name);
        } else {
            // Look up in globals
            int found = 0;
            for (toplevel_def_t *g = cg->globals; g; g = g->next) {
                if (strcmp(g->name, lam->free_vars[i]) == 0) {
                    emit_indent(cg);
                    fprintf(out, "((scm_closure_t *)scm_to_ptr(%s))->free_vars[%zu] = %s;\n",
                            result, i, g->c_name);
                    found = 1;
                    break;
                }
            }
            if (!found) {
                char msg[128];
                snprintf(msg, sizeof(msg), "Unbound variable: %s", lam->free_vars[i]);
                codegen_error(cg, msg, expr);
            }
        }
    }
}

// Emit let expression
static void emit_let(codegen_t *cg, ast_node_t *expr, const char *result, int in_tail) {
    FILE *out = cg->func_out ? cg->func_out : cg->out;

    ast_node_t *bindings = ast_car(ast_cdr(expr));
    ast_node_t *body = ast_cdr(ast_cdr(expr));

    // Create new scope
    env_t *saved_env = cg->env;
    cg->env = env_create(saved_env);

    // Emit all binding values first (let semantics - parallel binding)
    size_t num_bindings = ast_list_length(bindings);
    char **temps = xmalloc(num_bindings * sizeof(char *));
    char **names = xmalloc(num_bindings * sizeof(char *));

    ast_node_t *b = bindings;
    for (size_t i = 0; i < num_bindings; i++) {
        ast_node_t *binding = ast_car(b);
        ast_node_t *var = ast_car(binding);
        ast_node_t *val = ast_car(ast_cdr(binding));

        temps[i] = new_temp(cg);
        names[i] = compiler_strdup(symbol_name(var));

        emit_indent(cg); fprintf(out, "scm_val %s;\n", temps[i]);
        emit_expr(cg, val, temps[i]);  // Binding values are not in tail position

        b = ast_cdr(b);
    }

    // Add bindings to environment
    for (size_t i = 0; i < num_bindings; i++) {
        env_add(cg->env, names[i], temps[i], 0, -1);
    }

    // Emit body - last expression inherits tail position
    while (ast_is_pair(body)) {
        ast_node_t *next = ast_cdr(body);
        int is_last = ast_is_nil(next);
        emit_expr_tail(cg, ast_car(body), result, is_last ? in_tail : 0);
        body = next;
    }

    // Cleanup
    for (size_t i = 0; i < num_bindings; i++) {
        free(temps[i]);
        free(names[i]);
    }
    free(temps);
    free(names);

    env_free(cg->env);
    cg->env = saved_env;
}

// Emit let* expression
static void emit_let_star(codegen_t *cg, ast_node_t *expr, const char *result, int in_tail) {
    FILE *out = cg->func_out ? cg->func_out : cg->out;

    ast_node_t *bindings = ast_car(ast_cdr(expr));
    ast_node_t *body = ast_cdr(ast_cdr(expr));

    // Create new scope
    env_t *saved_env = cg->env;
    cg->env = env_create(saved_env);

    // Emit bindings sequentially (not in tail position)
    ast_node_t *b = bindings;
    while (ast_is_pair(b)) {
        ast_node_t *binding = ast_car(b);
        ast_node_t *var = ast_car(binding);
        ast_node_t *val = ast_car(ast_cdr(binding));

        char *t = new_temp(cg);
        emit_indent(cg); fprintf(out, "scm_val %s;\n", t);
        emit_expr(cg, val, t);
        env_add(cg->env, symbol_name(var), t, 0, -1);

        b = ast_cdr(b);
    }

    // Emit body - last expression inherits tail position
    while (ast_is_pair(body)) {
        ast_node_t *next = ast_cdr(body);
        int is_last = ast_is_nil(next);
        emit_expr_tail(cg, ast_car(body), result, is_last ? in_tail : 0);
        body = next;
    }

    env_free(cg->env);
    cg->env = saved_env;
}

// Emit letrec expression
static void emit_letrec(codegen_t *cg, ast_node_t *expr, const char *result, int in_tail) {
    FILE *out = cg->func_out ? cg->func_out : cg->out;

    ast_node_t *bindings = ast_car(ast_cdr(expr));
    ast_node_t *body = ast_cdr(ast_cdr(expr));

    // Create new scope
    env_t *saved_env = cg->env;
    cg->env = env_create(saved_env);

    // First, declare all variables (for mutual recursion)
    size_t num_bindings = ast_list_length(bindings);
    char **temps = xmalloc(num_bindings * sizeof(char *));

    ast_node_t *b = bindings;
    for (size_t i = 0; i < num_bindings; i++) {
        ast_node_t *binding = ast_car(b);
        ast_node_t *var = ast_car(binding);

        temps[i] = new_temp(cg);
        emit_indent(cg); fprintf(out, "scm_val %s = SCM_VOID;\n", temps[i]);
        env_add(cg->env, symbol_name(var), temps[i], 0, -1);

        b = ast_cdr(b);
    }

    // Now evaluate and assign values (not in tail position)
    b = bindings;
    for (size_t i = 0; i < num_bindings; i++) {
        ast_node_t *binding = ast_car(b);
        ast_node_t *val = ast_car(ast_cdr(binding));
        emit_expr(cg, val, temps[i]);
        b = ast_cdr(b);
    }

    // Emit body - last expression inherits tail position
    while (ast_is_pair(body)) {
        ast_node_t *next = ast_cdr(body);
        int is_last = ast_is_nil(next);
        emit_expr_tail(cg, ast_car(body), result, is_last ? in_tail : 0);
        body = next;
    }

    for (size_t i = 0; i < num_bindings; i++) {
        free(temps[i]);
    }
    free(temps);

    env_free(cg->env);
    cg->env = saved_env;
}

// Emit define (top-level only for now)
static void emit_define(codegen_t *cg, ast_node_t *expr, const char *result) {
    FILE *out = cg->func_out ? cg->func_out : cg->out;

    ast_node_t *rest = ast_cdr(expr);
    ast_node_t *second = ast_car(rest);

    if (second->type == AST_PAIR) {
        // (define (name args...) body) -> (define name (lambda (args...) body))
        ast_node_t *name_node = ast_car(second);
        ast_node_t *params = ast_cdr(second);
        ast_node_t *body = ast_cdr(rest);

        char *name = symbol_name(name_node);
        char *sane_name = sanitize_name(name);
        char *c_name = xmalloc(strlen(sane_name) + 8);
        snprintf(c_name, strlen(sane_name) + 8, "_g_%s", sane_name);
        free(sane_name);

        // Register global before compiling (for recursion)
        toplevel_def_t *def = xmalloc(sizeof(toplevel_def_t));
        def->name = compiler_strdup(name);
        def->c_name = c_name;
        def->next = cg->globals;
        cg->globals = def;

        // Find the lambda_info that was created during scanning (match by params pointer)
        lambda_info_t *lam = NULL;
        for (lambda_info_t *l = cg->lambdas; l; l = l->next) {
            if (l->params == params) {
                lam = l;
                break;
            }
        }

        if (!lam) {
            codegen_error(cg, "Internal error: lambda not found for define", expr);
            return;
        }

        // Emit closure creation directly
        emit_indent(cg); fprintf(out, "%s = scm_make_closure(%s, %zu);\n", c_name, lam->c_func_name, lam->num_free);

        // Fill in captured variables (similar to emit_lambda)
        for (size_t i = 0; i < lam->num_free; i++) {
            binding_t *b = env_lookup(cg->env, lam->free_vars[i]);
            if (b) {
                emit_indent(cg);
                fprintf(out, "((scm_closure_t *)scm_to_ptr(%s))->free_vars[%zu] = %s;\n",
                        c_name, i, b->c_name);
            } else {
                // Look up in globals
                int found = 0;
                for (toplevel_def_t *g = cg->globals; g; g = g->next) {
                    if (strcmp(g->name, lam->free_vars[i]) == 0) {
                        emit_indent(cg);
                        fprintf(out, "((scm_closure_t *)scm_to_ptr(%s))->free_vars[%zu] = %s;\n",
                                c_name, i, g->c_name);
                        found = 1;
                        break;
                    }
                }
                if (!found) {
                    char msg[128];
                    snprintf(msg, sizeof(msg), "Unbound variable: %s", lam->free_vars[i]);
                    codegen_error(cg, msg, expr);
                }
            }
        }

        emit_indent(cg); fprintf(out, "%s = SCM_VOID;\n", result);
    } else if (second->type == AST_SYMBOL) {
        // (define name value)
        char *name = symbol_name(second);
        char *sane_name = sanitize_name(name);
        char *c_name = xmalloc(strlen(sane_name) + 8);
        snprintf(c_name, strlen(sane_name) + 8, "_g_%s", sane_name);
        free(sane_name);

        // Register global
        toplevel_def_t *def = xmalloc(sizeof(toplevel_def_t));
        def->name = compiler_strdup(name);
        def->c_name = c_name;
        def->next = cg->globals;
        cg->globals = def;

        ast_node_t *val = ast_car(ast_cdr(rest));
        emit_expr(cg, val, c_name);

        emit_indent(cg); fprintf(out, "%s = SCM_VOID;\n", result);
    } else {
        codegen_error(cg, "Invalid define syntax", expr);
    }
}

// Emit begin expression
static void emit_begin(codegen_t *cg, ast_node_t *expr, const char *result, int in_tail) {
    ast_node_t *body = ast_cdr(expr);
    while (ast_is_pair(body)) {
        ast_node_t *next = ast_cdr(body);
        int is_last = ast_is_nil(next);
        emit_expr_tail(cg, ast_car(body), result, is_last ? in_tail : 0);
        body = next;
    }
}

// Helper to emit a closure call - either tail (bounce) or non-tail (scm_call)
static void emit_closure_call(codegen_t *cg, const char *closure_name, char **arg_temps, size_t argc, const char *result, int in_tail) {
    FILE *out = cg->func_out ? cg->func_out : cg->out;

    if (in_tail && cg->in_lambda) {
        // Tail call in lambda body: return a thunk (bounce) with our continuation _k
        emit_indent(cg);
        fprintf(out, "%s = scm_bounce_n(%s, %zu, _k", result, closure_name, argc + 1);
        for (size_t i = 0; i < argc; i++) {
            fprintf(out, ", %s", arg_temps[i]);
        }
        fprintf(out, ");\n");
        emit_indent(cg);
        fprintf(out, "return %s;\n", result);
    } else {
        // Non-tail call: use scm_call which handles CPS internally
        emit_indent(cg);
        fprintf(out, "%s = scm_call(%s, %zu", result, closure_name, argc);
        for (size_t i = 0; i < argc; i++) {
            fprintf(out, ", %s", arg_temps[i]);
        }
        fprintf(out, ");\n");
    }
}

// Emit function call
static void emit_call(codegen_t *cg, ast_node_t *expr, const char *result, int in_tail) {
    FILE *out = cg->func_out ? cg->func_out : cg->out;

    ast_node_t *func = ast_car(expr);
    ast_node_t *args = ast_cdr(expr);

    // Check special forms
    if (func->type == AST_SYMBOL) {
        const char *name = symbol_name(func);

        if (strcmp(name, "quote") == 0) {
            emit_quoted_datum(cg, ast_car(args), result);
            return;
        }
        if (strcmp(name, "if") == 0) { emit_if(cg, expr, result, in_tail); return; }
        if (strcmp(name, "lambda") == 0) {
            emit_lambda(cg, expr, result);
            // Lambda creates a closure - if in tail position, bounce to continuation
            if (in_tail && cg->in_lambda) {
                emit_indent(cg);
                fprintf(out, "return scm_bounce(_k, %s);\n", result);
            }
            return;
        }
        if (strcmp(name, "let") == 0) { emit_let(cg, expr, result, in_tail); return; }
        if (strcmp(name, "let*") == 0) { emit_let_star(cg, expr, result, in_tail); return; }
        if (strcmp(name, "letrec") == 0) { emit_letrec(cg, expr, result, in_tail); return; }
        if (strcmp(name, "define") == 0) { emit_define(cg, expr, result); return; }
        if (strcmp(name, "begin") == 0) { emit_begin(cg, expr, result, in_tail); return; }

        // call/cc (call-with-current-continuation)
        // In CPS, this is simple: pass current continuation to f as both its continuation and argument
        // (call/cc f) => f(_k, _k)
        if (strcmp(name, "call/cc") == 0 || strcmp(name, "call-with-current-continuation") == 0) {
            if (!cg->in_lambda) {
                codegen_error(cg, "call/cc can only be used inside a lambda", expr);
                return;
            }
            if (ast_list_length(args) != 1) {
                codegen_error(cg, "call/cc requires exactly 1 argument", expr);
                return;
            }

            // Evaluate the function argument
            char *func_temp = new_temp(cg);
            emit_indent(cg); fprintf(out, "scm_val %s;\n", func_temp);
            emit_expr(cg, ast_car(args), func_temp);

            // Create escape continuation wrapper - when user calls (k v),
            // it's treated as CPS call k(closure, _k, v), but the wrapper
            // ignores that _k and bounces to the real escape continuation with v
            char *escape_temp = new_temp(cg);
            emit_indent(cg); fprintf(out, "scm_val %s = scm_make_escape_cont(_k);\n", escape_temp);

            if (in_tail) {
                // Tail position: bounce to f with _k as continuation and wrapped escape as arg
                emit_indent(cg);
                fprintf(out, "%s = scm_bounce2(%s, _k, %s);\n", result, func_temp, escape_temp);
                emit_indent(cg);
                fprintf(out, "return %s;\n", result);
            } else {
                // Non-tail position: call f with wrapped escape continuation
                // If f returns normally (doesn't call the escape), use scm_call to get result
                // If f calls the escape continuation, control transfers out via _k
                emit_indent(cg);
                fprintf(out, "%s = scm_call(%s, 1, %s);\n", result, func_temp, escape_temp);
            }
            free(func_temp);
            free(escape_temp);
            return;
        }

        // values - return multiple values
        // (values v1 v2 ...) => scm_make_values_n(n, v1, v2, ...)
        if (strcmp(name, "values") == 0) {
            size_t argc = ast_list_length(args);
            if (argc == 0) {
                // (values) with no args - return void
                emit_indent(cg); fprintf(out, "%s = SCM_VOID;\n", result);
            } else if (argc == 1) {
                // (values v) - just evaluate and return the value
                emit_expr(cg, ast_car(args), result);
            } else {
                // (values v1 v2 ...) - create values object
                char **arg_temps = xmalloc(argc * sizeof(char *));
                ast_node_t *a = args;
                for (size_t i = 0; i < argc; i++) {
                    arg_temps[i] = new_temp(cg);
                    emit_indent(cg); fprintf(out, "scm_val %s;\n", arg_temps[i]);
                    emit_expr(cg, ast_car(a), arg_temps[i]);
                    a = ast_cdr(a);
                }
                emit_indent(cg);
                fprintf(out, "%s = scm_make_values_n(%zu", result, argc);
                for (size_t i = 0; i < argc; i++) {
                    fprintf(out, ", %s", arg_temps[i]);
                }
                fprintf(out, ");\n");
                for (size_t i = 0; i < argc; i++) free(arg_temps[i]);
                free(arg_temps);
            }
            // In tail position, bounce to continuation with the values
            if (in_tail && cg->in_lambda) {
                emit_indent(cg);
                fprintf(out, "return scm_bounce(_k, %s);\n", result);
            }
            return;
        }

        // call-with-values - call producer, apply consumer to results
        // (call-with-values producer consumer) => scm_call_with_values(producer, consumer)
        if (strcmp(name, "call-with-values") == 0) {
            if (ast_list_length(args) != 2) {
                codegen_error(cg, "call-with-values requires exactly 2 arguments", expr);
                return;
            }
            char *prod_temp = new_temp(cg);
            char *cons_temp = new_temp(cg);
            emit_indent(cg); fprintf(out, "scm_val %s;\n", prod_temp);
            emit_indent(cg); fprintf(out, "scm_val %s;\n", cons_temp);
            emit_expr(cg, ast_car(args), prod_temp);
            emit_expr(cg, ast_car(ast_cdr(args)), cons_temp);

            emit_indent(cg);
            fprintf(out, "%s = scm_call_with_values(%s, %s);\n", result, prod_temp, cons_temp);

            // In tail position, bounce to continuation with the result
            if (in_tail && cg->in_lambda) {
                emit_indent(cg);
                fprintf(out, "return scm_bounce(_k, %s);\n", result);
            }
            free(prod_temp);
            free(cons_temp);
            return;
        }

        // Check for primitive (primitives are always non-tail - they're leaf operations)
        primitive_t *prim = find_primitive(name);
        if (prim) {
            size_t argc = ast_list_length(args);
            if ((int)argc < prim->min_args) {
                char msg[128];
                snprintf(msg, sizeof(msg), "%s requires at least %d argument(s)", prim->scheme_name, prim->min_args);
                codegen_error(cg, msg, expr);
                return;
            }
            if (prim->max_args >= 0 && (int)argc > prim->max_args) {
                char msg[128];
                snprintf(msg, sizeof(msg), "%s accepts at most %d argument(s)", prim->scheme_name, prim->max_args);
                codegen_error(cg, msg, expr);
                return;
            }

            char **arg_temps = xmalloc(argc * sizeof(char *));
            ast_node_t *a = args;
            for (size_t i = 0; i < argc; i++) {
                arg_temps[i] = new_temp(cg);
                emit_indent(cg); fprintf(out, "scm_val %s;\n", arg_temps[i]);
                emit_expr(cg, ast_car(a), arg_temps[i]);
                a = ast_cdr(a);
            }

            emit_indent(cg);
            if (prim->is_variadic) {
                fprintf(out, "%s = %s(%zu", result, prim->c_name, argc);
                for (size_t i = 0; i < argc; i++) fprintf(out, ", %s", arg_temps[i]);
                fprintf(out, ");\n");
            } else {
                fprintf(out, "%s = %s(", result, prim->c_name);
                for (size_t i = 0; i < argc; i++) {
                    if (i > 0) fprintf(out, ", ");
                    fprintf(out, "%s", arg_temps[i]);
                }
                fprintf(out, ");\n");
            }

            // If in tail position in a lambda, return with bounce to continuation
            if (in_tail && cg->in_lambda) {
                emit_indent(cg);
                fprintf(out, "return scm_bounce(_k, %s);\n", result);
            }

            for (size_t i = 0; i < argc; i++) free(arg_temps[i]);
            free(arg_temps);
            return;
        }

        // Check for global function
        for (toplevel_def_t *g = cg->globals; g; g = g->next) {
            if (strcmp(g->name, name) == 0) {
                // Call closure
                size_t argc = ast_list_length(args);
                char **arg_temps = xmalloc(argc * sizeof(char *));
                ast_node_t *a = args;
                for (size_t i = 0; i < argc; i++) {
                    arg_temps[i] = new_temp(cg);
                    emit_indent(cg); fprintf(out, "scm_val %s;\n", arg_temps[i]);
                    emit_expr(cg, ast_car(a), arg_temps[i]);
                    a = ast_cdr(a);
                }

                emit_closure_call(cg, g->c_name, arg_temps, argc, result, in_tail);

                for (size_t i = 0; i < argc; i++) free(arg_temps[i]);
                free(arg_temps);
                return;
            }
        }

        // Check local binding
        binding_t *b = env_lookup(cg->env, name);
        if (b) {
            size_t argc = ast_list_length(args);
            char **arg_temps = xmalloc(argc * sizeof(char *));
            ast_node_t *a = args;
            for (size_t i = 0; i < argc; i++) {
                arg_temps[i] = new_temp(cg);
                emit_indent(cg); fprintf(out, "scm_val %s;\n", arg_temps[i]);
                emit_expr(cg, ast_car(a), arg_temps[i]);
                a = ast_cdr(a);
            }

            emit_closure_call(cg, b->c_name, arg_temps, argc, result, in_tail);

            for (size_t i = 0; i < argc; i++) free(arg_temps[i]);
            free(arg_temps);
            return;
        }
    }

    // General case: evaluate function expression
    char *func_temp = new_temp(cg);
    emit_indent(cg); fprintf(out, "scm_val %s;\n", func_temp);
    emit_expr(cg, func, func_temp);

    size_t argc = ast_list_length(args);
    char **arg_temps = xmalloc(argc * sizeof(char *));
    ast_node_t *a = args;
    for (size_t i = 0; i < argc; i++) {
        arg_temps[i] = new_temp(cg);
        emit_indent(cg); fprintf(out, "scm_val %s;\n", arg_temps[i]);
        emit_expr(cg, ast_car(a), arg_temps[i]);
        a = ast_cdr(a);
    }

    emit_closure_call(cg, func_temp, arg_temps, argc, result, in_tail);

    free(func_temp);
    for (size_t i = 0; i < argc; i++) free(arg_temps[i]);
    free(arg_temps);
}

// Emit expression with tail position tracking
static void emit_expr_tail(codegen_t *cg, ast_node_t *expr, const char *result, int in_tail) {
    if (cg->had_error) return;
    FILE *out = cg->func_out ? cg->func_out : cg->out;

    switch (expr->type) {
        case AST_FIXNUM:
            emit_indent(cg); fprintf(out, "%s = scm_from_fixnum(%lldLL);\n", result, (long long)expr->value.fixnum);
            // If in tail position in a lambda, return with bounce to continuation
            if (in_tail && cg->in_lambda) {
                emit_indent(cg); fprintf(out, "return scm_bounce(_k, %s);\n", result);
            }
            break;
        case AST_FLONUM:
            emit_indent(cg); fprintf(out, "%s = scm_make_flonum(%a);\n", result, expr->value.flonum);
            if (in_tail && cg->in_lambda) {
                emit_indent(cg); fprintf(out, "return scm_bounce(_k, %s);\n", result);
            }
            break;
        case AST_RATIONAL:
            emit_indent(cg); fprintf(out, "%s = scm_make_rational(%lldLL, %lldLL);\n", result,
                    (long long)expr->value.rational.numerator, (long long)expr->value.rational.denominator);
            if (in_tail && cg->in_lambda) {
                emit_indent(cg); fprintf(out, "return scm_bounce(_k, %s);\n", result);
            }
            break;
        case AST_BOOLEAN:
            emit_indent(cg); fprintf(out, "%s = %s;\n", result, expr->value.boolean ? "SCM_TRUE" : "SCM_FALSE");
            if (in_tail && cg->in_lambda) {
                emit_indent(cg); fprintf(out, "return scm_bounce(_k, %s);\n", result);
            }
            break;
        case AST_STRING:
            emit_indent(cg); fprintf(out, "%s = scm_make_string(\"%.*s\", %zu);\n", result,
                    (int)expr->value.string.length, expr->value.string.data, expr->value.string.length);
            if (in_tail && cg->in_lambda) {
                emit_indent(cg); fprintf(out, "return scm_bounce(_k, %s);\n", result);
            }
            break;
        case AST_CHAR:
            emit_indent(cg); fprintf(out, "%s = scm_make_char(%u);\n", result, expr->value.character);
            if (in_tail && cg->in_lambda) {
                emit_indent(cg); fprintf(out, "return scm_bounce(_k, %s);\n", result);
            }
            break;
        case AST_SYMBOL: {
            const char *name = symbol_name(expr);
            binding_t *b = env_lookup(cg->env, name);
            if (b) {
                emit_indent(cg); fprintf(out, "%s = %s;\n", result, b->c_name);
            } else {
                // Check globals
                for (toplevel_def_t *g = cg->globals; g; g = g->next) {
                    if (strcmp(g->name, name) == 0) {
                        emit_indent(cg); fprintf(out, "%s = %s;\n", result, g->c_name);
                        if (in_tail && cg->in_lambda) {
                            emit_indent(cg); fprintf(out, "return scm_bounce(_k, %s);\n", result);
                        }
                        return;
                    }
                }
                char msg[128];
                snprintf(msg, sizeof(msg), "Unbound variable: %s", name);
                codegen_error(cg, msg, expr);
                return;
            }
            if (in_tail && cg->in_lambda) {
                emit_indent(cg); fprintf(out, "return scm_bounce(_k, %s);\n", result);
            }
            break;
        }
        case AST_NIL:
            emit_indent(cg); fprintf(out, "%s = SCM_NIL;\n", result);
            if (in_tail && cg->in_lambda) {
                emit_indent(cg); fprintf(out, "return scm_bounce(_k, %s);\n", result);
            }
            break;
        case AST_PAIR:
            emit_call(cg, expr, result, in_tail);
            break;
        default:
            codegen_error(cg, "Unknown expression type", expr);
    }
}

// Emit expression (non-tail position)
static void emit_expr(codegen_t *cg, ast_node_t *expr, const char *result) {
    emit_expr_tail(cg, expr, result, 0);
}

// Forward declaration
static void scan_for_lambdas(codegen_t *cg, ast_node_t *expr);

// Scan an expression tree and collect all lambda info without emitting code
static void scan_for_lambdas(codegen_t *cg, ast_node_t *expr) {
    if (!expr) return;

    if (expr->type == AST_PAIR) {
        ast_node_t *first = ast_car(expr);
        if (first && first->type == AST_SYMBOL) {
            const char *name = symbol_name(first);
            if (strcmp(name, "lambda") == 0) {
                // Found a lambda - collect it
                ast_node_t *params = ast_car(ast_cdr(expr));
                ast_node_t *body = ast_cdr(ast_cdr(expr));

                // Count parameters
                size_t num_params = 0;
                ast_node_t *p = params;
                while (ast_is_pair(p)) { num_params++; p = ast_cdr(p); }

                // Collect free variables
                char **free_vars = NULL;
                size_t num_free = 0, cap_free = 0;
                env_t *param_env = env_create(NULL);
                p = params;
                while (ast_is_pair(p)) {
                    ast_node_t *param = ast_car(p);
                    if (param->type == AST_SYMBOL) {
                        env_add(param_env, symbol_name(param), "", 1, -1);
                    }
                    p = ast_cdr(p);
                }
                ast_node_t *b = body;
                while (ast_is_pair(b)) {
                    collect_free_vars(cg, ast_car(b), param_env, &free_vars, &num_free, &cap_free);
                    b = ast_cdr(b);
                }
                env_free(param_env);

                // Create lambda info
                lambda_info_t *lam = xmalloc(sizeof(lambda_info_t));
                lam->id = cg->lambda_counter++;
                lam->c_func_name = xmalloc(32);
                snprintf(lam->c_func_name, 32, "_lambda_%d", lam->id);
                lam->ast = expr;  // Store reference to original AST
                lam->params = params;
                lam->body = body;
                lam->free_vars = free_vars;
                lam->num_free = num_free;
                lam->next = cg->lambdas;
                cg->lambdas = lam;

                // Recursively scan the body
                b = body;
                while (ast_is_pair(b)) {
                    scan_for_lambdas(cg, ast_car(b));
                    b = ast_cdr(b);
                }
                return;
            }
            // Handle other special forms
            if (strcmp(name, "quote") == 0) {
                return;  // Don't scan inside quotes
            }
            if (strcmp(name, "if") == 0) {
                scan_for_lambdas(cg, ast_car(ast_cdr(expr)));  // test
                scan_for_lambdas(cg, ast_car(ast_cdr(ast_cdr(expr))));  // consequent
                if (!ast_is_nil(ast_cdr(ast_cdr(ast_cdr(expr))))) {
                    scan_for_lambdas(cg, ast_car(ast_cdr(ast_cdr(ast_cdr(expr)))));  // alternate
                }
                return;
            }
            if (strcmp(name, "define") == 0) {
                ast_node_t *second = ast_car(ast_cdr(expr));
                if (second->type == AST_PAIR) {
                    // (define (name args...) body) - treat body as a lambda
                    ast_node_t *params = ast_cdr(second);
                    ast_node_t *body = ast_cdr(ast_cdr(expr));

                    // Count parameters
                    size_t num_params = 0;
                    ast_node_t *p = params;
                    while (ast_is_pair(p)) { num_params++; p = ast_cdr(p); }
                    (void)num_params;  // Unused but kept for consistency

                    // Collect free variables
                    char **free_vars = NULL;
                    size_t num_free = 0, cap_free = 0;
                    env_t *param_env = env_create(NULL);
                    p = params;
                    while (ast_is_pair(p)) {
                        ast_node_t *param = ast_car(p);
                        if (param->type == AST_SYMBOL) {
                            env_add(param_env, symbol_name(param), "", 1, -1);
                        }
                        p = ast_cdr(p);
                    }
                    ast_node_t *b = body;
                    while (ast_is_pair(b)) {
                        collect_free_vars(cg, ast_car(b), param_env, &free_vars, &num_free, &cap_free);
                        b = ast_cdr(b);
                    }
                    env_free(param_env);

                    // Create lambda info using the ORIGINAL define expression as the AST key
                    // We'll use a synthetic lambda expression as the key
                    lambda_info_t *lam = xmalloc(sizeof(lambda_info_t));
                    lam->id = cg->lambda_counter++;
                    lam->c_func_name = xmalloc(32);
                    snprintf(lam->c_func_name, 32, "_lambda_%d", lam->id);
                    // Create a synthetic lambda AST for matching later
                    lam->ast = ast_pair(ast_symbol("lambda", 6), ast_pair(params, body));
                    lam->params = params;
                    lam->body = body;
                    lam->free_vars = free_vars;
                    lam->num_free = num_free;
                    lam->next = cg->lambdas;
                    cg->lambdas = lam;

                    // Recursively scan the body
                    b = body;
                    while (ast_is_pair(b)) {
                        scan_for_lambdas(cg, ast_car(b));
                        b = ast_cdr(b);
                    }
                } else {
                    // (define name value) - scan the value
                    scan_for_lambdas(cg, ast_car(ast_cdr(ast_cdr(expr))));
                }
                return;
            }
            if (strcmp(name, "set!") == 0) {
                scan_for_lambdas(cg, ast_car(ast_cdr(ast_cdr(expr))));
                return;
            }
            if (strcmp(name, "let") == 0 || strcmp(name, "let*") == 0 || strcmp(name, "letrec") == 0) {
                ast_node_t *bindings = ast_car(ast_cdr(expr));
                while (ast_is_pair(bindings)) {
                    ast_node_t *binding = ast_car(bindings);
                    scan_for_lambdas(cg, ast_car(ast_cdr(binding)));
                    bindings = ast_cdr(bindings);
                }
                ast_node_t *body = ast_cdr(ast_cdr(expr));
                while (ast_is_pair(body)) {
                    scan_for_lambdas(cg, ast_car(body));
                    body = ast_cdr(body);
                }
                return;
            }
            if (strcmp(name, "begin") == 0) {
                ast_node_t *body = ast_cdr(expr);
                while (ast_is_pair(body)) {
                    scan_for_lambdas(cg, ast_car(body));
                    body = ast_cdr(body);
                }
                return;
            }
        }
        // General application - scan all subexpressions
        ast_node_t *e = expr;
        while (ast_is_pair(e)) {
            scan_for_lambdas(cg, ast_car(e));
            e = ast_cdr(e);
        }
    }
}

// Emit lambda function definition (CPS style - takes continuation _k)
static void emit_lambda_def(codegen_t *cg, lambda_info_t *lam) {
    FILE *out = cg->out;

    // Function signature (CPS: add _k parameter after _closure)
    fprintf(out, "static scm_val %s(scm_val _closure, scm_val _k", lam->c_func_name);

    size_t num_params = 0;
    ast_node_t *p = lam->params;
    while (ast_is_pair(p)) { num_params++; p = ast_cdr(p); }

    for (size_t i = 0; i < num_params; i++) {
        fprintf(out, ", scm_val _arg%zu", i);
    }
    fprintf(out, ") {\n");

    // Create parameter bindings
    env_t *saved_env = cg->env;
    int saved_in_lambda = cg->in_lambda;
    cg->env = env_create(NULL);
    cg->in_lambda = 1;  // We're now inside a lambda body

    // Add closure captures
    for (size_t i = 0; i < lam->num_free; i++) {
        char c_name[64];
        snprintf(c_name, sizeof(c_name), "((scm_closure_t *)scm_to_ptr(_closure))->free_vars[%zu]", i);
        env_add(cg->env, lam->free_vars[i], c_name, 0, (int)i);
    }

    // Add parameters
    p = lam->params;
    for (size_t i = 0; ast_is_pair(p); i++, p = ast_cdr(p)) {
        ast_node_t *param = ast_car(p);
        if (param->type == AST_SYMBOL) {
            char arg_name[32];
            snprintf(arg_name, sizeof(arg_name), "_arg%zu", i);
            env_add(cg->env, symbol_name(param), arg_name, 1, -1);
        }
    }

    // Emit body - last expression is in tail position
    fprintf(out, "    scm_val _result;\n");
    cg->indent = 1;

    ast_node_t *body = lam->body;
    while (ast_is_pair(body)) {
        ast_node_t *next = ast_cdr(body);
        int is_last = ast_is_nil(next);
        // Last expression in body is in tail position
        emit_expr_tail(cg, ast_car(body), "_result", is_last);
        body = next;
    }

    // Note: The return statement is now emitted by emit_expr_tail when in_tail=1
    // But we need a fallback for empty bodies (shouldn't happen in practice)
    fprintf(out, "}\n\n");

    env_free(cg->env);
    cg->env = saved_env;
    cg->in_lambda = saved_in_lambda;
}

// Emit program
void codegen_emit_program(codegen_t *cg, ast_node_t **exprs, size_t count) {
    // First pass: collect all top-level defines for forward references
    for (size_t i = 0; i < count; i++) {
        ast_node_t *expr = exprs[i];
        if (ast_is_pair(expr)) {
            ast_node_t *first = ast_car(expr);
            if (first && first->type == AST_SYMBOL && strcmp(symbol_name(first), "define") == 0) {
                ast_node_t *second = ast_car(ast_cdr(expr));
                char *name;
                if (second->type == AST_PAIR) {
                    name = symbol_name(ast_car(second));
                } else {
                    name = symbol_name(second);
                }
                char *sane_name = sanitize_name(name);
                char *c_name = xmalloc(strlen(sane_name) + 8);
                snprintf(c_name, strlen(sane_name) + 8, "_g_%s", sane_name);
                free(sane_name);
                toplevel_def_t *def = xmalloc(sizeof(toplevel_def_t));
                def->name = compiler_strdup(name);
                def->c_name = c_name;
                def->next = cg->globals;
                cg->globals = def;
            }
        }
    }

    // Second pass: scan all expressions to collect all lambdas (including nested)
    for (size_t i = 0; i < count; i++) {
        scan_for_lambdas(cg, exprs[i]);
    }

    // Create temporary file to buffer all output
    // This allows us to avoid outputting partial code on error
    FILE *final_out = cg->out;
    cg->out = tmpfile();
    if (!cg->out) {
        fprintf(stderr, "Failed to create temp file\n");
        exit(1);
    }

    // Create another temp file for function bodies
    cg->func_out = tmpfile();
    if (!cg->func_out) {
        fprintf(stderr, "Failed to create temp file\n");
        fclose(cg->out);
        exit(1);
    }

    // Emit includes
    fprintf(cg->out, "#include \"runtime/types.h\"\n");
    fprintf(cg->out, "#include \"runtime/prims.h\"\n");
    fprintf(cg->out, "#include <stdio.h>\n\n");

    // Emit forward declarations for globals
    for (toplevel_def_t *g = cg->globals; g; g = g->next) {
        fprintf(cg->out, "static scm_val %s;\n", g->c_name);
    }
    fprintf(cg->out, "\n");

    // Emit forward declarations for all lambdas (CPS style with _k parameter)
    for (lambda_info_t *lam = cg->lambdas; lam; lam = lam->next) {
        size_t num_params = 0;
        for (ast_node_t *p = lam->params; ast_is_pair(p); p = ast_cdr(p)) num_params++;
        fprintf(cg->out, "static scm_val %s(scm_val _closure, scm_val _k", lam->c_func_name);
        for (size_t i = 0; i < num_params; i++) {
            fprintf(cg->out, ", scm_val _arg%zu", i);
        }
        fprintf(cg->out, ");\n");
    }
    if (cg->lambdas) fprintf(cg->out, "\n");

    // Emit main body to temp file
    fprintf(cg->func_out, "// Main body\n");
    fprintf(cg->func_out, "static void _run_main(void) {\n");
    fprintf(cg->func_out, "    scm_val _result = SCM_VOID;\n\n");

    cg->indent = 1;
    for (size_t i = 0; i < count; i++) {
        emit_expr(cg, exprs[i], "_result");
        if (cg->had_error) break;
    }

    // On error, clean up and return early (don't output partial code)
    if (cg->had_error) {
        fclose(cg->func_out);
        fclose(cg->out);
        cg->func_out = NULL;
        cg->out = final_out;
        return;
    }

    fprintf(cg->func_out, "\n    scm_print(_result);\n");
    fprintf(cg->func_out, "    printf(\"\\n\");\n");
    fprintf(cg->func_out, "}\n\n");

    // Save and clear func_out so lambda body code goes to cg->out
    FILE *saved_func_out = cg->func_out;
    cg->func_out = NULL;

    // Emit all lambda definitions (all lambdas were pre-collected)
    // Reverse the list to emit in definition order (oldest first)
    lambda_info_t *reversed = NULL;
    for (lambda_info_t *l = cg->lambdas; l; ) {
        lambda_info_t *next = l->next;
        l->next = reversed;
        reversed = l;
        l = next;
    }
    cg->lambdas = reversed;

    for (lambda_info_t *lam = cg->lambdas; lam; lam = lam->next) {
        emit_lambda_def(cg, lam);
        if (cg->had_error) break;
    }

    // Restore func_out for copying
    cg->func_out = saved_func_out;

    // On error, don't output the code
    if (cg->had_error) {
        fclose(cg->func_out);
        fclose(cg->out);
        cg->func_out = NULL;
        cg->out = final_out;
        return;
    }

    // Copy func_out (main body) to cg->out
    fseek(cg->func_out, 0, SEEK_SET);
    int c;
    while ((c = fgetc(cg->func_out)) != EOF) {
        fputc(c, cg->out);
    }
    fclose(cg->func_out);
    cg->func_out = NULL;

    // Emit main function
    fprintf(cg->out, "int main(void) {\n");
    fprintf(cg->out, "    scm_init();\n");
    fprintf(cg->out, "    _run_main();\n");
    fprintf(cg->out, "    scm_shutdown();\n");
    fprintf(cg->out, "    return 0;\n");
    fprintf(cg->out, "}\n");

    // Copy buffered output to final destination
    FILE *temp_out = cg->out;
    cg->out = final_out;
    fseek(temp_out, 0, SEEK_SET);
    while ((c = fgetc(temp_out)) != EOF) {
        fputc(c, cg->out);
    }
    fclose(temp_out);
}
