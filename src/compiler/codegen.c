#include <math.h>
#include "codegen.h"
#include "expansion_nodes.h"
#include "memory.h"
#include "runtime/types.h"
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
    static const char hex[] = "0123456789abcdef";
    char *result = xmalloc(3 * len + 1), *out = result;
    for (size_t i = 0; i < len; i++) {
        unsigned c = (unsigned char)name[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) {
            *out++ = (char)c;
        } else {
            *out++ = '_';
            *out++ = hex[c >> 4];
            *out++ = hex[c & 15];
        }
    }
    *out = 0;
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
    cg->evaluator_imports = 0;
    cg->modules = NULL;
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

void codegen_destroy(codegen_t *cg) {
    env_free(cg->env);
    while (cg->lambdas) {
        lambda_info_t *lam = cg->lambdas;
        cg->lambdas = lam->next;
        for (size_t i = 0; i < lam->num_free; i++) free(lam->free_vars[i]);
        free(lam->free_vars);
        free(lam->c_func_name);
        free(lam);
    }
    while (cg->globals) {
        toplevel_def_t *g = cg->globals;
        cg->globals = g->next;
        free(g->c_name);
        free(g->name);
        free(g);
    }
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
    return strcmp(identifier_key(node), name) == 0;
}

// Primitives table (forward declaration for free var collection)
typedef struct {
    const char *scheme_name;
    const char *c_name;
    int min_args;
    int max_args;
    int is_variadic;
    const char *shared_id;
} primitive_t;

extern primitive_t primitives[];

static const char *const evaluator_imports[] = {
    "eval", "environment", "interaction-environment", "scheme-report-environment", "null-environment",
    "load", "call-with-port", "call-with-input-file", "call-with-output-file",
    "with-input-from-file", "with-output-to-file", "vector-map", "string-map", "vector-for-each",
    "string-for-each", "make-parameter", "command-line", "get-environment-variable",
    "get-environment-variables", "exit", "emergency-exit", "\xff%parameterize",
    "current-input-port", "current-output-port", "current-error-port", "\xff%run-control",
    "call/cc", "call-with-current-continuation", "dynamic-wind", "with-exception-handler",
    "raise", "raise-continuable", "error", "map", "for-each", "member", "assoc", "read"
};

static int evaluator_import(const char *name) {
    if (!strncmp(name, "\xffstd:", 5)) name += 5;
    for (size_t i = 0; i < sizeof(evaluator_imports) / sizeof(*evaluator_imports); i++)
        if (!strcmp(evaluator_imports[i], name)) return (int)i;
    return -1;
}

// Forward declarations
static void emit_expr(codegen_t *cg, ast_node_t *expr, const char *result);
static void emit_expr_tail(codegen_t *cg, ast_node_t *expr, const char *result, int in_tail);
static void bind_formals(env_t *env, ast_node_t *params) {
    for (; ast_is_pair(params); params = ast_cdr(params)) {
        ast_node_t *p = ast_car(params);
        if (ast_is_symbol(p)) env_add(env, identifier_key(p), "", 1, -1);
    }
    if (ast_is_symbol(params)) env_add(env, identifier_key(params), "", 1, -1);
}

static void collect_free_vars(codegen_t *cg, ast_node_t *expr, env_t *bound, char ***vars, size_t *count, size_t *cap);

static int recursive_binding_form(const char *name) {
    return !strcmp(name, "letrec") || !strcmp(name, "letrec*");
}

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
            const char *name = identifier_key(expr);
            // If not bound locally, it's a free variable (unless it's a primitive or global)
            if (!is_bound(bound, name)) {
                // Check if it's a primitive
                int is_prim = !strncmp(name, "\xffstd:", 5) || evaluator_import(name) >= 0;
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
                if (is_bound(cg->env, name) || (!is_prim && !is_global)) {
                    add_free_var(vars, count, cap, name);
                }
            }
            break;
        }
        case AST_PAIR: {
            ast_node_t *first = ast_car(expr);
            if (first && first->type == AST_SYMBOL) {
                const char *name = identifier_key(first);
                if (strcmp(name, "quote") == 0) return;
                if (!strcmp(name, "lambda") || (!strcmp(name, "case-lambda") &&
                        !is_bound(bound, name) && !is_bound(cg->env, name))) {
                    int multi = !strcmp(name, "case-lambda");
                    ast_node_t *clauses = ast_cdr(expr);
                    while (ast_is_pair(clauses)) {
                        ast_node_t *clause = multi ? ast_car(clauses) : clauses;
                        env_t *inner = env_create(bound);
                        bind_formals(inner, ast_car(clause));
                        for (ast_node_t *b = ast_cdr(clause); ast_is_pair(b); b = ast_cdr(b))
                            collect_free_vars(cg, ast_car(b), inner, vars, count, cap);
                        env_free(inner);
                        if (!multi) break;
                        clauses = ast_cdr(clauses);
                    }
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
                        env_add(inner, identifier_key(var), "", 0, -1);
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
                                env_add(inner, identifier_key(p), "", 1, -1);
                            }
                            params = ast_cdr(params);
                        }
                        if (ast_is_symbol(params)) env_add(inner, identifier_key(params), "", 1, -1);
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
                if (strcmp(name, "begin") == 0 ||
                    ((!strcmp(name, "and") || !strcmp(name, "or")) &&
                     !is_bound(bound, name) && !is_bound(cg->env, name))) {
                    ast_node_t *body = ast_cdr(expr);
                    while (ast_is_pair(body)) {
                        collect_free_vars(cg, ast_car(body), bound, vars, count, cap);
                        body = ast_cdr(body);
                    }
                    return;
                }
                if (!strcmp(name, "set!") || !strcmp(name, "\xffinit!")) {
                    collect_free_vars(cg, ast_car(ast_cdr(expr)), bound, vars, count, cap);
                    collect_free_vars(cg, ast_car(ast_cdr(ast_cdr(expr))), bound, vars, count, cap);
                    return;
                }
                if (!is_bound(cg->env, name) && (!strcmp(name, "call-with-values") || !strcmp(name, "\xffvalues-call"))) {
                    // (call-with-values producer consumer) - collect from both
                    collect_free_vars(cg, ast_car(ast_cdr(expr)), bound, vars, count, cap);
                    collect_free_vars(cg, ast_car(ast_cdr(ast_cdr(expr))), bound, vars, count, cap);
                    return;
                }
                if (recursive_binding_form(name)) {
                    ast_node_t *bindings = ast_car(ast_cdr(expr));
                    ast_node_t *body = ast_cdr(ast_cdr(expr));
                    env_t *inner = env_create(bound);
                    // All bindings are visible in all values and body
                    ast_node_t *b = bindings;
                    while (ast_is_pair(b)) {
                        ast_node_t *binding = ast_car(b);
                        ast_node_t *var = ast_car(binding);
                        env_add(inner, identifier_key(var), "", 0, -1);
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
#define PSCM_BUILTIN(id, name, minimum, maximum, ...) {name, NULL, minimum, maximum, 0, "SCM_BUILTIN_" #id},
#include "runtime/builtins.def"
#undef PSCM_BUILTIN
    // Port predicates
    // File ports
    // Character I/O (variadic for optional port)
    {"read", "scm_read", 0, 1, 1, NULL},
    // Binary I/O
    // Exception handling
    {"raise", "scm_raise", 1, 1, 0, NULL},
    {"raise-continuable", "scm_raise_continuable", 1, 1, 0, NULL},
    {"error", "scm_error_object", 1, -1, 1, NULL},
    {"with-exception-handler", "scm_with_exception_handler", 2, 2, 0, NULL},
    // Dynamic-wind
    {"dynamic-wind", "scm_dynamic_wind", 3, 3, 0, NULL},
    // Higher-order functions
    {"\xffuninitialized", NULL, 0, 0, 0, NULL},
    {"apply", NULL, 2, -1, 0, NULL},
    {"\xffrecord-type", "scm_record_descriptor", 2, 2, 0, NULL},
    {"\xffrecord-proc", "scm_record_binding", 3, 3, 0, NULL},
    {"call/cc", NULL, 1, 1, 0, NULL},
    {"call-with-current-continuation", NULL, 1, 1, 0, NULL},
    {"force", NULL, 1, 1, 0, NULL},
    {"\xffpromise", "scm_delay_thunk", 1, 1, 0, NULL},
    {"\xfflazy", "scm_delay_force_thunk", 1, 1, 0, NULL},
    {"call-with-values", NULL, 2, 2, 0, NULL},
    {"map", "scm_map", 2, -1, 1, NULL},
    {"for-each", "scm_for_each", 2, -1, 1, NULL},
    {NULL, NULL, 0, 0, 0, NULL}
};

static primitive_t *find_primitive(const char *name) {
    if (!strncmp(name, "\xffstd:", 5)) name += 5;
    for (int i = 0; primitives[i].scheme_name; i++) {
        if (strcmp(primitives[i].scheme_name, name) == 0)
            return &primitives[i];
    }
    return NULL;
}

int codegen_uses_evaluator(const char *name) {
    return evaluator_import(name) >= 0;
}

static void emit_c_bytes(FILE *out, const char *bytes, size_t length) {
    fputc('"', out);
    for (size_t i = 0; i < length; i++) {
        unsigned c = (unsigned char)bytes[i];
        if (c >= 32 && c <= 126 && c != '"' && c != '\\' && c != '?') fputc((int)c, out);
        else fprintf(out, "\\%03o", c);
    }
    fputc('"', out);
}

// Emit quoted datum
typedef struct emitted_label {
    struct emitted_label *next;
    ast_node_t *node;
    char *temp;
} emitted_label_t;

static void emit_datum(codegen_t *cg, ast_node_t *datum, const char *result, emitted_label_t **labels) {
    FILE *out = cg->func_out ? cg->func_out : cg->out;

    switch (datum->type) {
        case AST_LABEL: case AST_REFERENCE: {
            ast_node_t *target = ast_label_target(datum);
            emitted_label_t *entry = *labels;
            while (entry && entry->node != target) entry = entry->next;
            if (!entry) {
                entry = xmalloc(sizeof(*entry));
                *entry = (emitted_label_t){*labels, target, new_temp(cg)};
                *labels = entry;
                emit_indent(cg); fprintf(out, "scm_val %s;\n", entry->temp);
                emit_datum(cg, target, entry->temp, labels);
            }
            emit_indent(cg); fprintf(out, "%s = %s;\n", result, entry->temp);
            break;
        }
        case AST_NIL:
            emit_indent(cg); fprintf(out, "%s = SCM_NIL;\n", result);
            break;
        case AST_BOOLEAN:
            emit_indent(cg); fprintf(out, "%s = %s;\n", result, datum->value.boolean ? "SCM_TRUE" : "SCM_FALSE");
            break;
        case AST_FIXNUM:
            emit_indent(cg); fprintf(out, "%s = scm_from_fixnum(%lldLL);\n", result, (long long)datum->value.fixnum);
            break;
        case AST_NUMBER_TEXT:
            emit_indent(cg); fprintf(out,"%s = scm_number_from_text(",result);
            emit_c_bytes(out,datum->value.string.data,datum->value.string.length);
            fprintf(out,", %zu, 10);\n",datum->value.string.length);
            break;
        case AST_FLONUM:
            emit_indent(cg);
            if (isfinite(datum->value.flonum)) fprintf(out, "%s = scm_make_flonum(%a);\n", result, datum->value.flonum);
            else fprintf(out,"%s = scm_make_flonum(%s%s);\n",result,signbit(datum->value.flonum)?"-":"",isnan(datum->value.flonum)?"NAN":"INFINITY");
            break;
        case AST_RATIONAL:
            emit_indent(cg); fprintf(out, "%s = scm_make_rational(%lldLL, %lldLL);\n", result,
                    (long long)datum->value.rational.numerator, (long long)datum->value.rational.denominator);
            break;
        case AST_STRING: case AST_SYMBOL: {
            int symbol = datum->type == AST_SYMBOL;
            size_t length = symbol ? datum->value.symbol.length : datum->value.string.length;
            emit_indent(cg);
            fprintf(out, "%s = %s(", result, symbol ? "scm_intern" : "scm_make_string");
            emit_c_bytes(out, symbol ? datum->value.symbol.name : datum->value.string.data, length);
            fprintf(out, ", %zu);\n", length);
            break;
        }
        case AST_BYTEVECTOR: {
            size_t length = datum->value.bytevector.length;
            emit_indent(cg); fprintf(out, "%s = scm_make_bytevector(%zu, 0);\n", result, length);
            for (size_t i = 0; i < length; i++) {
                emit_indent(cg); fprintf(out, "((scm_bytevector_t *)scm_to_ptr(%s))->data[%zu] = %u;\n",
                                         result, i, (unsigned)datum->value.bytevector.data[i]);
            }
            break;
        }
        case AST_CHAR:
            emit_indent(cg); fprintf(out, "%s = scm_make_char(%u);\n", result, datum->value.character);
            break;
        case AST_PAIR: {
            char *car_t = new_temp(cg), *cdr_t = new_temp(cg);
            emit_indent(cg); fprintf(out, "scm_val %s, %s;\n", car_t, cdr_t);
            emit_indent(cg); fprintf(out, "%s = scm_cons(SCM_VOID, SCM_NIL);\n", result);
            emit_datum(cg, datum->value.pair.car, car_t, labels);
            emit_datum(cg, datum->value.pair.cdr, cdr_t, labels);
            emit_indent(cg); fprintf(out, "scm_set_car(%s, %s); scm_set_cdr(%s, %s);\n", result, car_t, result, cdr_t);
            free(car_t); free(cdr_t);
            break;
        }
        case AST_VECTOR: {
            emit_indent(cg); fprintf(out, "%s = scm_make_vector(%zu, SCM_VOID);\n", result, datum->value.vector.length);
            char *elem_t = new_temp(cg);
            emit_indent(cg); fprintf(out, "scm_val %s;\n", elem_t);
            for (size_t i = 0; i < datum->value.vector.length; i++) {
                emit_datum(cg, datum->value.vector.elements[i], elem_t, labels);
                emit_indent(cg); fprintf(out, "((scm_vector_t *)scm_to_ptr(%s))->elements[%zu] = %s;\n", result, i, elem_t);
            }
            free(elem_t);
            break;
        }
        default:
            codegen_error(cg, "Unknown datum type in quote", datum);
    }
}

static void emit_quoted_datum(codegen_t *cg, ast_node_t *node, const char *result) {
    emitted_label_t *labels = NULL;
    emit_datum(cg, node, result, &labels);
    while (labels) {
        emitted_label_t *next = labels->next;
        free(labels->temp);
        free(labels);
        labels = next;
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
    emit_indent(cg); fprintf(out, "%s = scm_make_compiled_proc(%s, %zu);\n", result, lam->c_func_name, lam->num_free);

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

// Captures share a Scheme heap location. Uncaptured locals use ordinary C slots.
static int captured_name(codegen_t *cg, const char *name) {
    for (lambda_info_t *lam = cg->lambdas; lam; lam = lam->next)
        for (size_t i = 0; i < lam->num_free; i++)
            if (!strcmp(name, lam->free_vars[i])) return 1;
    return 0;
}

static void bind_local(codegen_t *cg, const char *name, const char *slot) {
    if (captured_name(cg, name)) {
        FILE *out = cg->func_out ? cg->func_out : cg->out;
        emit_indent(cg);
        fprintf(out, "%s = scm_cons(%s, SCM_NIL);\n", slot, slot);
    }
    env_add(cg->env, name, slot, 0, -1);
}

static void store_value(codegen_t *cg, const char *slot, int boxed, int require_initialized, ast_node_t *value) {
    FILE *out = cg->func_out ? cg->func_out : cg->out;
    char *temp = new_temp(cg);
    emit_indent(cg); fprintf(out, "scm_val %s;\n", temp);
    emit_expr(cg, value, temp);
    if (require_initialized) {
        emit_indent(cg);
        fprintf(out, boxed ? "scm_initialized(scm_car(%s));\n" : "scm_initialized(%s);\n", slot);
    }
    emit_indent(cg);
    if (boxed) fprintf(out, "scm_set_car(%s, %s);\n", slot, temp);
    else fprintf(out, "%s = %s;\n", slot, temp);
    free(temp);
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
        names[i] = compiler_strdup(identifier_key(var));

        emit_indent(cg); fprintf(out, "scm_val %s;\n", temps[i]);
        emit_expr(cg, val, temps[i]);  // Binding values are not in tail position

        b = ast_cdr(b);
    }

    // Add bindings to environment
    for (size_t i = 0; i < num_bindings; i++) {
        bind_local(cg, names[i], temps[i]);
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
        bind_local(cg, identifier_key(var), t);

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
        bind_local(cg, identifier_key(var), temps[i]);

        b = ast_cdr(b);
    }

    // Now evaluate and assign values (not in tail position)
    b = bindings;
    for (size_t i = 0; i < num_bindings; i++) {
        ast_node_t *binding = ast_car(b);
        ast_node_t *val = ast_car(ast_cdr(binding));
        store_value(cg, temps[i], captured_name(cg, identifier_key(ast_car(binding))), 0, val);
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

    ast_node_t *id = ast_is_pair(second) ? ast_car(second) : second;
    const char *name = identifier_key(id);
    toplevel_def_t *global = cg->globals;
    while (global && strcmp(global->name, name)) global = global->next;
    if (!global) {
        codegen_error(cg, "definition has no top-level location", expr);
        return;
    }
    const char *c_name = global->c_name;
    if (ast_is_pair(second)) {
        ast_node_t *params = ast_cdr(second);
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
        emit_indent(cg); fprintf(out, "%s = scm_make_compiled_proc(%s, %zu);\n", c_name, lam->c_func_name, lam->num_free);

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

static void emit_short_circuit(codegen_t *cg, ast_node_t *expr, const char *result,
                               int in_tail, int conjunction) {
    FILE *out = cg->func_out ? cg->func_out : cg->out;
    ast_node_t *operands = ast_cdr(expr);
    int tail_return = in_tail && cg->in_lambda;

    if (ast_is_nil(operands)) {
        emit_indent(cg);
        fprintf(out, "%s = %s;\n", result, conjunction ? "SCM_TRUE" : "SCM_FALSE");
        if (tail_return) {
            emit_indent(cg);
            fprintf(out, "return scm_bounce(_k, %s);\n", result);
        }
        return;
    }

    if (ast_is_pair(operands) && ast_is_nil(ast_cdr(operands))) {
        emit_expr_tail(cg, ast_car(operands), result, in_tail);
        return;
    }

    char *value = new_temp(cg);
    emit_indent(cg); fprintf(out, "do {\n");
    cg->indent++;
    emit_indent(cg); fprintf(out, "scm_val %s;\n", value);
    while (ast_is_pair(operands)) {
        ast_node_t *next = ast_cdr(operands);
        if (ast_is_nil(next)) {
            emit_expr_tail(cg, ast_car(operands), result, in_tail);
            break;
        }
        emit_expr(cg, ast_car(operands), value);
        emit_indent(cg);
        fprintf(out, "if (%sscm_is_truthy(%s)) {\n", conjunction ? "!" : "", value);
        cg->indent++;
        if (tail_return) {
            emit_indent(cg); fprintf(out, "return scm_bounce(_k, %s);\n", value);
        } else {
            emit_indent(cg); fprintf(out, "%s = %s;\n", result, value);
            emit_indent(cg); fprintf(out, "break;\n");
        }
        cg->indent--;
        emit_indent(cg); fprintf(out, "}\n");
        operands = next;
    }
    if (!ast_is_pair(operands))
        codegen_error(cg, "Expected proper operand list for and/or", expr);
    cg->indent--;
    emit_indent(cg); fprintf(out, "} while (0);\n");
    free(value);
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
        emit_indent(cg);
        fprintf(out, "%s = scm_call_array(%s, %zu, ", result, closure_name, argc);
        if (argc) {
            fprintf(out, "(scm_val[]){");
            for (size_t i = 0; i < argc; i++)
                fprintf(out, "%s%s", i ? ", " : "", arg_temps[i]);
            fprintf(out, "}");
        } else fprintf(out, "NULL");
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
        const char *name = identifier_key(func);

        if (strcmp(name, "quote") == 0) {
            emit_quoted_datum(cg, ast_car(args), result);
            if (in_tail && cg->in_lambda) {
                emit_indent(cg);
                fprintf(out, "return scm_bounce(_k, %s);\n", result);
            }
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
        if (recursive_binding_form(name)) { emit_letrec(cg, expr, result, in_tail); return; }
        if (strcmp(name, "define") == 0) { emit_define(cg, expr, result); return; }
        if (strcmp(name, "begin") == 0) { emit_begin(cg, expr, result, in_tail); return; }

        int shadowed = is_bound(cg->env, name);
        for (toplevel_def_t *g = cg->globals; !shadowed && g; g = g->next)
            shadowed = strcmp(g->name, name) == 0;
        if (!shadowed && !strcmp(name, "case-lambda")) {
            emit_lambda(cg, expr, result);
            return;
        }
        if (!shadowed && (!strcmp(name, "set!") || !strcmp(name, "\xffinit!"))) {
            if (ast_list_length(args) != 2 || !ast_is_symbol(ast_car(args))) {
                codegen_error(cg, "set! requires a variable and an expression", expr);
                return;
            }
            const char *target = identifier_key(ast_car(args));
            binding_t *local = env_lookup(cg->env, target);
            const char *slot = local ? local->c_name : NULL;
            for (toplevel_def_t *g = cg->globals; !slot && g; g = g->next)
                if (!strcmp(g->name, target)) slot = g->c_name;
            if (!slot) {
                codegen_error(cg, "set! target is unbound or imported", expr);
                return;
            }
            store_value(cg, slot, local && captured_name(cg, target), !strcmp(name, "set!"), ast_car(ast_cdr(args)));
            emit_indent(cg); fprintf(out, "%s = SCM_VOID;\n", result);
            if (in_tail && cg->in_lambda) {
                emit_indent(cg); fprintf(out, "return scm_bounce(_k, %s);\n", result);
            }
            return;
        }
        if (!shadowed && (!strcmp(name, "and") || !strcmp(name, "or"))) {
            emit_short_circuit(cg, expr, result, in_tail, !strcmp(name, "and"));
            return;
        }
        // call-with-values - call producer, apply consumer to results
        // (call-with-values producer consumer) => scm_call_with_values(producer, consumer)
        if (!shadowed && (!strcmp(name, "call-with-values") || !strcmp(name, "\xffvalues-call"))) {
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
            if (in_tail && cg->in_lambda)
                fprintf(out, "return scm_bounce_with_values(%s, %s, _k);\n", prod_temp, cons_temp);
            else
                fprintf(out, "%s = scm_call_with_values(%s, %s);\n", result, prod_temp, cons_temp);
            free(prod_temp);
            free(cons_temp);
            return;
        }

        primitive_t *prim = find_primitive(name);
        if (prim && !shadowed && evaluator_import(name) < 0 && (prim->shared_id || prim->c_name)) {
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
            if (prim->shared_id) {
                fprintf(out, "%s = scm_builtin_invoke(%s, %zu, ", result, prim->shared_id, argc);
                if (argc) {
                    fprintf(out, "(scm_val[]){");
                    for (size_t i = 0; i < argc; i++) fprintf(out, "%s%s", i ? ", " : "", arg_temps[i]);
                    fprintf(out, "}");
                } else fprintf(out, "NULL");
                fprintf(out, ");\n");
            } else if (prim->is_variadic) {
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
        case AST_NUMBER_TEXT:
        case AST_FLONUM:
            emit_quoted_datum(cg,expr,result);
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
        case AST_LABEL: case AST_REFERENCE: {
            ast_node_t *target = ast_label_target(expr);
            if (ast_is_pair(target)) {
                codegen_error(cg, "labelled compound expressions require quotation", expr);
                break;
            }
            if (ast_is_symbol(target)) {
                emit_expr_tail(cg, target, result, in_tail);
                break;
            }
        }
        /* fall through */
        case AST_STRING: case AST_VECTOR: case AST_BYTEVECTOR:
            emit_quoted_datum(cg, expr, result);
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
            const char *name = identifier_key(expr);
            binding_t *b = env_lookup(cg->env, name);
            if (b) {
                emit_indent(cg);
                fprintf(out, captured_name(cg, name) ? "%s = scm_initialized(scm_car(%s));\n" :
                                                       "%s = scm_initialized(%s);\n", result, b->c_name);
            } else {
                // Check globals
                for (toplevel_def_t *g = cg->globals; g; g = g->next) {
                    if (strcmp(g->name, name) == 0) {
                        emit_indent(cg); fprintf(out, "%s = scm_initialized(%s);\n", result, g->c_name);
                        if (in_tail && cg->in_lambda) {
                            emit_indent(cg); fprintf(out, "return scm_bounce(_k, %s);\n", result);
                        }
                        return;
                    }
                }
                primitive_t *prim = find_primitive(name);
                int service = evaluator_import(name);
                if (service >= 0) {
                    cg->evaluator_imports |= UINT64_C(1) << service;
                    emit_indent(cg); fprintf(out, "%s = _service_%d;\n", result, service);

                } else if (!strcmp(name, "\xffuninitialized")) {
                    emit_indent(cg); fprintf(out, "%s = SCM_UNINITIALIZED;\n", result);
                } else if (!strcmp(name, "force")) {
                    emit_indent(cg); fprintf(out, "%s = _force;\n", result);
                } else if (!strcmp(name, "apply") || !strcmp(name, "call-with-values")) {
                    emit_indent(cg);
                    fprintf(out, "%s = %s;\n", result, !strcmp(name, "apply") ? "_apply" : "_call_with_values");
                } else if (prim && prim->shared_id) {
                    emit_indent(cg);
                    fprintf(out, "%s = scm_builtin_procedure(%s);\n", result, prim->shared_id);
                } else {
                    char msg[128];
                    snprintf(msg, sizeof(msg), "Unbound variable: %s", name);
                    codegen_error(cg, msg, expr);
                    return;
                }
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

static void scan_lambda_body(codegen_t *cg, lambda_info_t *lam, ast_node_t *params,
                             ast_node_t *body, size_t *capacity) {
    env_t *parameters = env_create(NULL);
    for (ast_node_t *p = params; !ast_is_nil(p); p = ast_cdr(p)) {
        ast_node_t *param = ast_is_pair(p) ? ast_car(p) : p;
        if (!ast_is_symbol(param) || is_bound(parameters, identifier_key(param))) {
            codegen_error(cg, "expected distinct formal parameter names", lam->ast);
            env_free(parameters);
            return;
        }
        env_add(parameters, identifier_key(param), "", 1, -1);
        if (ast_is_symbol(p)) break;
    }
    for (ast_node_t *b = body; ast_is_pair(b); b = ast_cdr(b))
        collect_free_vars(cg, ast_car(b), parameters, &lam->free_vars, &lam->num_free, capacity);

    parameters->parent = cg->env;
    cg->env = parameters;
    for (ast_node_t *b = body; ast_is_pair(b); b = ast_cdr(b))
        scan_for_lambdas(cg, ast_car(b));
    cg->env = parameters->parent;
    env_free(parameters);
}

// Scan an expression tree and collect all lambda info without emitting code
static void scan_for_lambdas(codegen_t *cg, ast_node_t *expr) {
    if (!expr) return;

    if (expr->type == AST_PAIR) {
        ast_node_t *first = ast_car(expr);
        if (first && first->type == AST_SYMBOL) {
            const char *name = identifier_key(first);
            int shorthand = strcmp(name, "define") == 0 && ast_is_pair(ast_car(ast_cdr(expr)));
            int multi = !strcmp(name, "case-lambda") && !is_bound(cg->env, name);
            if (multi || shorthand || strcmp(name, "lambda") == 0) {
                ast_node_t *head = ast_car(ast_cdr(expr));
                ast_node_t *params = shorthand ? ast_cdr(head) : head;
                ast_node_t *body = ast_cdr(ast_cdr(expr));
                lambda_info_t *lam = xmalloc(sizeof(*lam));
                lam->id = cg->lambda_counter++;
                lam->c_func_name = xmalloc(32);
                snprintf(lam->c_func_name, 32, "_lambda_%d", lam->id);
                lam->ast = expr;
                lam->params = params;
                lam->body = body;
                lam->clauses = multi ? ast_cdr(expr) : NULL;
                lam->num_free = 0;
                lam->free_vars = NULL;
                lam->next = cg->lambdas;
                cg->lambdas = lam;

                size_t capacity = 0;
                if (multi) {
                    ast_node_t *clauses = ast_cdr(expr);
                    for (; ast_is_pair(clauses); clauses = ast_cdr(clauses)) {
                        ast_node_t *clause = ast_car(clauses);
                        if (!ast_is_pair(clause) || !ast_is_pair(ast_cdr(clause))) {
                            codegen_error(cg, "invalid case-lambda clause", expr);
                            return;
                        }
                        scan_lambda_body(cg, lam, ast_car(clause), ast_cdr(clause), &capacity);
                    }
                    if (!ast_is_nil(clauses)) codegen_error(cg, "expected proper case-lambda clauses", expr);
                } else scan_lambda_body(cg, lam, params, body, &capacity);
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
                scan_for_lambdas(cg, ast_car(ast_cdr(ast_cdr(expr))));
                return;
            }
            if (!strcmp(name, "set!") || !strcmp(name, "\xffinit!")) {
                scan_for_lambdas(cg, ast_car(ast_cdr(ast_cdr(expr))));
                return;
            }
            if (strcmp(name, "let") == 0 || strcmp(name, "let*") == 0 || recursive_binding_form(name)) {
                ast_node_t *bindings = ast_car(ast_cdr(expr));
                env_t *outer = cg->env;
                env_t *inner = env_create(outer);
                int recursive = recursive_binding_form(name);
                int sequential = strcmp(name, "let*") == 0;
                if (recursive) {
                    for (ast_node_t *b = bindings; ast_is_pair(b); b = ast_cdr(b)) {
                        ast_node_t *var = ast_car(ast_car(b));
                        if (ast_is_symbol(var)) env_add(inner, identifier_key(var), "", 0, -1);
                    }
                }
                cg->env = recursive || sequential ? inner : outer;
                for (ast_node_t *b = bindings; ast_is_pair(b); b = ast_cdr(b)) {
                    ast_node_t *binding = ast_car(b);
                    scan_for_lambdas(cg, ast_car(ast_cdr(binding)));
                    if (!recursive && ast_is_symbol(ast_car(binding)))
                        env_add(inner, identifier_key(ast_car(binding)), "", 0, -1);
                }
                cg->env = inner;
                for (ast_node_t *b = ast_cdr(ast_cdr(expr)); ast_is_pair(b); b = ast_cdr(b))
                    scan_for_lambdas(cg, ast_car(b));
                cg->env = outer;
                env_free(inner);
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

static void emit_lambda_clause(codegen_t *cg, ast_node_t *params, ast_node_t *body) {
    FILE *out = cg->out;
    size_t num_params = ast_list_length(params);
    ast_node_t *rest = params;
    while (ast_is_pair(rest)) rest = ast_cdr(rest);
    if (ast_is_symbol(rest) && !num_params) fprintf(out, "    {\n");
    else fprintf(out, "    if (argc %s %zu) {\n", ast_is_symbol(rest) ? ">=" : "==", num_params);
    env_t *captures = cg->env;
    cg->env = env_create(captures);
    cg->indent = 2;
    ast_node_t *p = params;
    for (size_t i = 0; ast_is_pair(p); i++, p = ast_cdr(p)) {
        ast_node_t *param = ast_car(p);
        if (param->type == AST_SYMBOL) {
            char arg_name[32];
            snprintf(arg_name, sizeof(arg_name), "_arg%zu", i);
            fprintf(out, "        scm_val %s = argv[%zu];\n", arg_name, i);
            bind_local(cg, identifier_key(param), arg_name);
        }
    }

    if (ast_is_symbol(p)) {
        fprintf(out, "        scm_val _rest = SCM_NIL;\n");
        fprintf(out, "        for (size_t i = argc; i > %zu; --i) _rest = scm_cons(argv[i-1], _rest);\n", num_params);
        bind_local(cg, identifier_key(p), "_rest");
    }

    // Emit body - last expression is in tail position
    fprintf(out, "        scm_val _result = SCM_VOID;\n");

    while (ast_is_pair(body)) {
        ast_node_t *next = ast_cdr(body);
        int is_last = ast_is_nil(next);
        // Last expression in body is in tail position
        emit_expr_tail(cg, ast_car(body), "_result", is_last);
        body = next;
    }

    // A tail call has already returned its thunk. Other forms can fall through.
    fprintf(out, "        return scm_bounce(_k, _result);\n    }\n");

    env_free(cg->env);
    cg->env = captures;
}

// Emit lambda function definition (CPS style - takes continuation _k)
static void emit_lambda_def(codegen_t *cg, lambda_info_t *lam) {
    FILE *out = cg->out;

    fprintf(out, "static scm_val %s(scm_val _closure, scm_val _k, size_t argc, const scm_val *argv) {\n",
            lam->c_func_name);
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

    if (lam->clauses) {
        for (ast_node_t *c = lam->clauses; ast_is_pair(c); c = ast_cdr(c)) {
            ast_node_t *clause = ast_car(c);
            emit_lambda_clause(cg, ast_car(clause), ast_cdr(clause));
        }
    } else emit_lambda_clause(cg, lam->params, lam->body);
    fprintf(out, "    scm_runtime_error(\"wrong number of arguments\");\n}\n\n");

    env_free(cg->env);
    cg->env = saved_env;
    cg->in_lambda = saved_in_lambda;
}

static void emit_module_images(codegen_t *cg) {
    size_t index = 0;
    for (const module_image_t *lib = cg->modules; lib; lib = lib->next, index++) {
        size_t ordinal = 0;
        for (const module_syntax_t *s = lib->syntax; s; s = s->next, ordinal++) {
            fprintf(cg->out, "    static const pscm_compiled_key keys_%zu_%zu[] = {\n", index, ordinal);
            for (const module_key_t *key = s->keys; key; key = key->next) {
                fprintf(cg->out, "        {%zu, ", key->index);
                emit_c_bytes(cg->out, key->key, strlen(key->key));
                fprintf(cg->out, "},\n");
            }
            fprintf(cg->out, "        {0, NULL}\n    };\n");
        }
        fprintf(cg->out, "    static const pscm_compiled_syntax syntax_%zu[] = {\n", index);
        ordinal = 0;
        for (const module_syntax_t *s = lib->syntax; s; s = s->next, ordinal++) {
            fprintf(cg->out, "        {");
            emit_c_bytes(cg->out, s->name, strlen(s->name));
            fprintf(cg->out, ", keys_%zu_%zu},\n", index, ordinal);
        }
        fprintf(cg->out, "        {NULL, NULL}\n    };\n");
        fprintf(cg->out, "    static const pscm_compiled_slot slots_%zu[] = {\n", index);
        for (const module_slot_t *s = lib->slots; s; s = s->next) {
            toplevel_def_t *g = cg->globals;
            while (g && strcmp(g->name, s->key)) g = g->next;
            if (!g) {
                codegen_error(cg, "missing compiled library location", NULL);
                return;
            }
            fprintf(cg->out, "        {");
            emit_c_bytes(cg->out, s->name, strlen(s->name));
            fprintf(cg->out, ", &%s},\n", g->c_name);
        }
        fprintf(cg->out, "        {NULL, NULL}\n    };\n");
    }
    fprintf(cg->out, "    static const pscm_compiled_library modules[] = {\n");
    index = 0;
    for (const module_image_t *lib = cg->modules; lib; lib = lib->next, index++) {
        fprintf(cg->out, "        {");
        emit_c_bytes(cg->out, lib->declaration, strlen(lib->declaration));
        fprintf(cg->out, ", ");
        emit_c_bytes(cg->out, lib->filename, strlen(lib->filename));
        fprintf(cg->out, ", slots_%zu, syntax_%zu},\n", index, index);
    }
    fprintf(cg->out, "        {NULL, NULL, NULL, NULL}\n    };\n");
}

static void emit_repl_slot(void *context, const char *name, ast_node_t *variable, ast_node_t *rules) {
    (void)rules;
    if (!variable || (unsigned char)name[0] == 0xff) return;
    codegen_t *cg = context;
    for (toplevel_def_t *g = cg->globals; g; g = g->next) {
        if (strcmp(g->name, identifier_key(variable))) continue;
        fputs("        {", cg->out);
        emit_c_bytes(cg->out, name, strlen(name));
        fprintf(cg->out, ", &%s},\n", g->c_name);
        return;
    }
}

// Emit program
void codegen_emit_program(codegen_t *cg, ast_node_t **exprs, size_t count) {
    // First pass: collect all top-level defines for forward references
    for (size_t i = 0; i < count; i++) {
        ast_node_t *expr = exprs[i];
        if (ast_is_pair(expr)) {
            ast_node_t *first = ast_car(expr);
            if (first && first->type == AST_SYMBOL && strcmp(identifier_key(first), "define") == 0) {
                ast_node_t *second = ast_car(ast_cdr(expr));
                const char *name;
                if (second->type == AST_PAIR) {
                    name = identifier_key(ast_car(second));
                } else {
                    name = identifier_key(second);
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
    fprintf(cg->out, "#include \"runtime/types.h\"\n#include \"runtime/session.h\"\n#include \"runtime/promise.h\"\n#include \"runtime/record.h\"\n");
    fprintf(cg->out, "#include <math.h>\n#include \"runtime/prims.h\"\n");
    fprintf(cg->out, "#include <stdio.h>\n\n");

    fprintf(cg->out, "static scm_val _apply, _call_with_values, _force;\n");

    // Emit forward declarations for globals
    for (toplevel_def_t *g = cg->globals; g; g = g->next) {
        fprintf(cg->out, "static scm_val %s;\n", g->c_name);
    }
    fprintf(cg->out, "\n");

    // Emit forward declarations for all lambdas (CPS style with _k parameter)
    for (lambda_info_t *lam = cg->lambdas; lam; lam = lam->next) {
        fprintf(cg->out, "static scm_val %s(scm_val, scm_val, size_t, const scm_val *);\n", lam->c_func_name);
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

    fprintf(cg->out, "static void _run_program(void) {\n");
    fprintf(cg->out, "    _force = scm_make_compiled_proc(scm_compiled_force, 0);\n");
    fprintf(cg->out, "    _apply = scm_make_compiled_proc(scm_compiled_apply, 0);\n");
    fprintf(cg->out, "    _call_with_values = scm_make_compiled_proc(scm_compiled_call_with_values, 0);\n");
    fprintf(cg->out, "    _run_main();\n}\n");
    if (cg->evaluator_imports || cg->repl_scope) {
        fprintf(final_out, "#include \"embed/compiled.h\"\n");
        fprintf(cg->out, "int main(int argc, char **argv) {\n    (void)argc;\n");
        fprintf(cg->out, "    static const pscm_compiled_import imports[] = {\n");
        for (size_t i = 0; i < sizeof(evaluator_imports) / sizeof(*evaluator_imports); i++) {
            if (!(cg->evaluator_imports & (UINT64_C(1) << i))) continue;
            fprintf(final_out, "static scm_val _service_%zu;\n", i);
            fprintf(cg->out, "        {\"%s\", &_service_%zu},\n", evaluator_imports[i][0] == (char)0xff ? evaluator_imports[i] + 1 : evaluator_imports[i], i);
        }
        fprintf(cg->out, "        {NULL, NULL}\n    };\n");
        emit_module_images(cg);
        fprintf(cg->out, "    static scm_val *const roots[] = {&_apply, &_force, &_call_with_values, ");
        for (toplevel_def_t *g = cg->globals; g; g = g->next)
            fprintf(cg->out, "&%s, ", g->c_name);
        for (size_t i = 0; i < sizeof(evaluator_imports) / sizeof(*evaluator_imports); i++)
            if (cg->evaluator_imports & (UINT64_C(1) << i)) fprintf(cg->out, "&_service_%zu, ", i);
        fputs("NULL};\n", cg->out);
        if (cg->repl_scope) {
            fputs("    static const pscm_compiled_slot bindings[] = {\n", cg->out);
            macro_defined_names(cg->repl_scope, emit_repl_slot, cg);
            fputs("        {NULL, NULL}\n    };\n", cg->out);
            fputs("    return pscm_run_compiled_repl(argv, imports, roots, modules, bindings, _run_program);\n}\n", cg->out);
        } else {
            fputs("    return pscm_run_compiled(argv, imports, roots, modules, _run_program);\n}\n", cg->out);
        }
    } else {
        fprintf(cg->out, "int main(void) {\n    scm_init();\n    _run_program();\n    scm_shutdown();\n    return 0;\n}\n");
    }

    // Copy buffered output to final destination
    FILE *temp_out = cg->out;
    cg->out = final_out;
    fseek(temp_out, 0, SEEK_SET);
    while ((c = fgetc(temp_out)) != EOF) {
        fputc(c, cg->out);
    }
    fclose(temp_out);
}
