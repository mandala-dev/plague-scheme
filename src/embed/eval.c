#include "eval.h"
#include "compiler/parser.h"
#include "runtime/prims.h"
#include "runtime/session.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { STEP_LIMIT = 10000, DEPTH_LIMIT = 128, ARGUMENT_LIMIT = 64, SOURCE_LIMIT = 65536 };

typedef struct binding {
    scm_val value;
    struct binding *next;
    char name[];
} binding_t;

typedef struct environment {
    binding_t *bindings;
    struct environment *parent;
    int captured;
} environment_t;

typedef struct form {
    ast_node_t *node;
    struct form *next;
    size_t owners;
} form_t;

struct pscm_vm {
    scm_runtime_session_t runtime;
    form_t *current_form;
    size_t source_forms;
    environment_t *global;
    FILE *output;
    pscm_handle *handles;
    unsigned steps;
    unsigned budget;
    unsigned entries;
    int (*interrupt)(void *);
    void *interrupt_context;
    unsigned depth;
};

typedef pscm_vm script_t;

typedef struct {
    script_t *script;
    environment_t *environment;
    ast_node_t *parameters;
    ast_node_t *body;
    form_t *form;
} procedure_t;

static scm_val evaluate(script_t *script, environment_t *env, ast_node_t *node);

static void eval_error(ast_node_t *node, const char *message) {
    scm_runtime_error("line %d, column %d: %s", node->line, node->column, message);
}

static void step(script_t *script) {
    if (script->steps >= script->budget) scm_runtime_error("Scheme execution step limit exceeded");
    if (script->interrupt && script->interrupt(script->interrupt_context))
        scm_runtime_error("Scheme evaluation interrupted");
    script->steps++;
}

static void trace_environment(scm_marker_t *marker, void *data) {
    environment_t *env = data;
    scm_mark_pointer(marker, env->parent);
    scm_mark_pointer(marker, env->bindings);
}

static void trace_binding(scm_marker_t *marker, void *data) {
    binding_t *binding = data;
    scm_mark_value(marker, binding->value);
    scm_mark_pointer(marker, binding->next);
}

static environment_t *make_environment(environment_t *parent) {
    environment_t *env = scm_session_object(sizeof(*env), trace_environment, NULL);
    env->parent = parent;
    return env;
}

static void release_environment(environment_t *env) {
    if (env->captured) return;
    while (env->bindings) {
        binding_t *binding = env->bindings;
        env->bindings = binding->next;
        scm_session_free(binding);
    }
    scm_session_free(env);
}

static binding_t *lookup(environment_t *env, const char *name) {
    for (; env; env = env->parent) {
        for (binding_t *binding = env->bindings; binding; binding = binding->next) {
            if (strcmp(binding->name, name) == 0) return binding;
        }
    }
    return NULL;
}

static void define(environment_t *env, const char *name, scm_val value) {
    for (binding_t *binding = env->bindings; binding; binding = binding->next) {
        if (strcmp(binding->name, name) == 0) {
            binding->value = value;
            return;
        }
    }
    size_t size = strlen(name) + 1;
    binding_t *binding = scm_session_object(sizeof(*binding) + size, trace_binding, NULL);
    memcpy(binding->name, name, size);
    binding->value = value;
    binding->next = env->bindings;
    env->bindings = binding;
}

static size_t form_length(ast_node_t *items, ast_node_t *source) {
    size_t count = 0;
    for (; ast_is_pair(items); items = ast_cdr(items)) count++;
    if (!ast_is_nil(items)) eval_error(source, "expected a proper form");
    return count;
}

static scm_val datum(ast_node_t *node) {
    switch (node->type) {
        case AST_NIL: return SCM_NIL;
        case AST_BOOLEAN: return node->value.boolean ? SCM_TRUE : SCM_FALSE;
        case AST_FIXNUM: return scm_from_fixnum(node->value.fixnum);
        case AST_FLONUM: return scm_make_flonum(node->value.flonum);
        case AST_RATIONAL: return scm_make_rational(node->value.rational.numerator,
                                                   node->value.rational.denominator);
        case AST_STRING: return scm_make_string(node->value.string.data, node->value.string.length);
        case AST_SYMBOL: return scm_make_symbol(node->value.symbol.name, node->value.symbol.length);
        case AST_CHAR: return scm_make_char(node->value.character);
        case AST_VECTOR: {
            scm_val value = scm_make_vector(node->value.vector.length, SCM_VOID);
            scm_vector_t *vector = scm_to_ptr(value);
            for (size_t i = 0; i < vector->length; i++) {
                vector->elements[i] = datum(node->value.vector.elements[i]);
            }
            return value;
        }
        case AST_BYTEVECTOR: {
            scm_val value = scm_make_bytevector(node->value.bytevector.length, 0);
            scm_bytevector_t *vector = scm_to_ptr(value);
            memcpy(vector->data, node->value.bytevector.data, vector->length);
            return value;
        }
        case AST_PAIR: {
            scm_val head = SCM_NIL;
            scm_val *tail = &head;
            for (; ast_is_pair(node); node = ast_cdr(node)) {
                *tail = scm_cons(datum(ast_car(node)), SCM_NIL);
                scm_pair_t *pair = scm_to_ptr(*tail);
                tail = &pair->cdr;
            }
            *tail = datum(node);
            return head;
        }
    }
    scm_runtime_error("unsupported datum");
    return SCM_VOID;
}

static scm_val sequence(script_t *script, environment_t *env, ast_node_t *forms) {
    scm_val result = SCM_VOID;
    for (; ast_is_pair(forms); forms = ast_cdr(forms)) {
        result = evaluate(script, env, ast_car(forms));
    }
    return result;
}

static scm_val call_interpreted(void *data, size_t argc, const scm_val *argv) {
    procedure_t *procedure = data;
    script_t *script = procedure->script;
    step(script);
    if (++script->depth > DEPTH_LIMIT) scm_runtime_error("Scheme call depth limit exceeded");
    environment_t *env = make_environment(procedure->environment);
    ast_node_t *parameters = procedure->parameters;
    size_t i = 0;
    for (; ast_is_pair(parameters); parameters = ast_cdr(parameters)) {
        if (i == argc) scm_runtime_error("too few arguments to Scheme procedure");
        define(env, symbol_name(ast_car(parameters)), argv[i++]);
    }
    if (ast_is_symbol(parameters)) {
        scm_val rest = SCM_NIL;
        for (size_t j = argc; j > i; j--) rest = scm_cons(argv[j - 1], rest);
        define(env, symbol_name(parameters), rest);
    } else if (i != argc) {
        scm_runtime_error("too many arguments to Scheme procedure");
    }
    form_t *caller_form = script->current_form;
    script->current_form = procedure->form;
    scm_val result = sequence(script, env, procedure->body);
    script->current_form = caller_form;
    release_environment(env);
    script->depth--;
    return result;
}

static void release_form(pscm_vm *vm, form_t *form) {
    if (--form->owners) return;
    ast_free(form->node);
    free(form);
    vm->source_forms--;
}

static void dispose_procedure(void *data) {
    procedure_t *procedure = data;
    release_form(procedure->script, procedure->form);
}

static void trace_procedure(scm_marker_t *marker, void *data) {
    procedure_t *procedure = data;
    scm_mark_pointer(marker, procedure->environment);
}

static scm_val managed_procedure(scm_array_proc_t function, void *data) {
    scm_val value = scm_make_array_proc(function, data);
    ((scm_closure_t *)scm_to_ptr(value))->header.flags |= SCM_CLOSURE_MANAGED_DATA;
    return value;
}

static scm_val make_procedure(script_t *script, environment_t *env,
                              ast_node_t *parameters, ast_node_t *body, ast_node_t *source) {
    if (!form_length(body, source)) eval_error(source, "procedure requires a body");
    ast_node_t *rest = parameters;
    for (; ast_is_pair(rest); rest = ast_cdr(rest)) {
        if (!ast_is_symbol(ast_car(rest))) eval_error(source, "expected parameter name");
    }
    if (!ast_is_nil(rest) && !ast_is_symbol(rest)) eval_error(source, "invalid parameter list");
    procedure_t *procedure = scm_session_object(sizeof(*procedure), trace_procedure, dispose_procedure);
    *procedure = (procedure_t){script, env, parameters, body, script->current_form};
    procedure->form->owners++;
    for (environment_t *scope = env; scope && !scope->captured; scope = scope->parent) {
        scope->captured = 1;
    }
    return managed_procedure(call_interpreted, procedure);
}

static int named(ast_node_t *node, const char *name) {
    return ast_is_symbol(node) && strcmp(symbol_name(node), name) == 0;
}

static scm_val evaluate_form(script_t *script, environment_t *env, ast_node_t *node) {
    ast_node_t *head = ast_car(node);
    ast_node_t *args = ast_cdr(node);
    size_t count = form_length(args, node);
    if (named(head, "quote")) {
        if (count != 1) eval_error(node, "quote expects one datum");
        return datum(ast_car(args));
    }
    if (named(head, "if")) {
        if (count < 2 || count > 3) eval_error(node, "if expects two or three operands");
        if (scm_is_truthy(evaluate(script, env, ast_car(args)))) {
            return evaluate(script, env, ast_car(ast_cdr(args)));
        }
        return count == 3 ? evaluate(script, env, ast_car(ast_cdr(ast_cdr(args)))) : SCM_VOID;
    }
    if (named(head, "begin")) return sequence(script, env, args);
    if (named(head, "and") || named(head, "or")) {
        int is_and = named(head, "and");
        scm_val result = is_and ? SCM_TRUE : SCM_FALSE;
        for (; ast_is_pair(args); args = ast_cdr(args)) {
            result = evaluate(script, env, ast_car(args));
            if (scm_is_truthy(result) != is_and) break;
        }
        return result;
    }
    if (named(head, "lambda")) {
        if (count < 2) eval_error(node, "lambda expects parameters and a body");
        return make_procedure(script, env, ast_car(args), ast_cdr(args), node);
    }
    if (named(head, "define") || named(head, "set!")) {
        if (count < 2) eval_error(node, "expected a binding and value");
        ast_node_t *target = ast_car(args);
        ast_node_t *body = ast_cdr(args);
        if (named(head, "define") && ast_is_pair(target) && ast_is_symbol(ast_car(target))) {
            scm_val value = make_procedure(script, env, ast_cdr(target), body, node);
            define(env, symbol_name(ast_car(target)), value);
        } else {
            if (count != 2 || !ast_is_symbol(target)) eval_error(node, "expected a binding name and value");
            const char *name = symbol_name(target);
            scm_val value = evaluate(script, env, ast_car(body));
            if (named(head, "define")) {
                define(env, name, value);
            } else {
                binding_t *binding = lookup(env, name);
                if (!binding) eval_error(target, "set! on an unbound variable");
                binding->value = value;
            }
        }
        return SCM_VOID;
    }
    if (named(head, "let") || named(head, "let*")) {
        if (count < 2) eval_error(node, "let expects bindings and a body");
        ast_node_t *bindings = ast_car(args);
        form_length(bindings, node);
        environment_t *local = make_environment(env);
        for (; ast_is_pair(bindings); bindings = ast_cdr(bindings)) {
            ast_node_t *binding = ast_car(bindings);
            if (form_length(binding, node) != 2 || !ast_is_symbol(ast_car(binding))) {
                eval_error(binding, "expected a name and initializer");
            }
            int sequential = named(head, "let*");
            scm_val value = evaluate(script, sequential ? local : env, ast_car(ast_cdr(binding)));
            if (sequential) local = make_environment(local);
            define(local, symbol_name(ast_car(binding)), value);
        }
        scm_val result = sequence(script, local, ast_cdr(args));
        while (local != env) {
            environment_t *parent = local->parent;
            release_environment(local);
            local = parent;
        }
        return result;
    }
    if (count > ARGUMENT_LIMIT) eval_error(node, "too many arguments");
    scm_val procedure = evaluate(script, env, head);
    scm_val argv[ARGUMENT_LIMIT];
    for (size_t i = 0; i < count; i++, args = ast_cdr(args)) {
        argv[i] = evaluate(script, env, ast_car(args));
    }
    return scm_call_array(procedure, count, argv);
}

static scm_val evaluate(script_t *script, environment_t *env, ast_node_t *node) {
    step(script);
    if (++script->depth > DEPTH_LIMIT) scm_runtime_error("Scheme evaluation depth limit exceeded");
    scm_val result;
    if (ast_is_symbol(node)) {
        binding_t *binding = lookup(env, symbol_name(node));
        if (!binding) scm_runtime_error("line %d, column %d: unbound variable %s",
                                       node->line, node->column, symbol_name(node));
        result = binding->value;
    } else {
        result = ast_is_pair(node) ? evaluate_form(script, env, node) : datum(node);
    }
    script->depth--;
    return result;
}
typedef struct {
    const char *name;
    size_t minimum;
    size_t maximum;
    scm_val (*unary)(scm_val);
    scm_val (*binary)(scm_val, scm_val);
    scm_val (*ternary)(scm_val, scm_val, scm_val);
    scm_val (*quaternary)(scm_val, scm_val, scm_val, scm_val);
    scm_array_proc_t variadic;
} primitive_t;

static scm_val arithmetic(void *data, size_t argc, const scm_val *argv) {
    const primitive_t *primitive = data;
    const char operation = primitive->name[0];
    scm_val identity = scm_from_fixnum(operation == '*' || operation == '/' ? 1 : 0);
    if (!argc) return identity;
    if (!scm_is_number(argv[0])) scm_runtime_error("%s: expected a number", primitive->name);
    if (argc == 1) return primitive->binary(identity, argv[0]);
    scm_val result = argv[0];
    for (size_t i = 1; i < argc; i++) result = primitive->binary(result, argv[i]);
    return result;
}

static scm_val compare(void *data, size_t argc, const scm_val *argv) {
    const primitive_t *primitive = data;
    for (size_t i = 1; i < argc; i++) {
        if (scm_is_false(primitive->binary(argv[i - 1], argv[i]))) return SCM_FALSE;
    }
    return SCM_TRUE;
}

static scm_val list_values(void *data, size_t argc, const scm_val *argv) {
    (void)data;
    scm_val list = SCM_NIL;
    while (argc) list = scm_cons(argv[--argc], list);
    return list;
}

static scm_val table_set(void *data, size_t argc, const scm_val *argv) {
    (void)data;
    if (argc % 2 == 0) scm_runtime_error("hash-table-set!: expected key/value pairs");
    scm_hash_table_set(1, argv[0]);
    for (size_t i = 1; i < argc; i += 2) scm_hash_table_set(3, argv[0], argv[i], argv[i + 1]);
    return SCM_VOID;
}

static scm_val table_delete(void *data, size_t argc, const scm_val *argv) {
    (void)data;
    int64_t count = scm_to_fixnum(scm_hash_table_delete(1, argv[0]));
    for (size_t i = 1; i < argc; i++) {
        count += scm_to_fixnum(scm_hash_table_delete(2, argv[0], argv[i]));
    }
    return scm_from_fixnum(count);
}

static scm_val script_error(void *data, size_t argc, const scm_val *argv) {
    (void)data;
    (void)argc;
    if (!scm_is_string(argv[0])) scm_runtime_error("error: expected a message string");
    scm_string_t *message = scm_to_ptr(argv[0]);
    scm_runtime_error("%s", message->data);
    return SCM_VOID;
}

#define UNARY(name, function) {name, 1, 1, .unary = function}
#define BINARY(name, function) {name, 2, 2, .binary = function}
#define NUMERIC(name, minimum, function, adapter) \
    {name, minimum, ARGUMENT_LIMIT, .binary = function, .variadic = adapter}

static const primitive_t primitives[] = {
    NUMERIC("+", 0, scm_add, arithmetic), NUMERIC("-", 1, scm_sub, arithmetic),
    NUMERIC("*", 0, scm_mul, arithmetic), NUMERIC("/", 1, scm_div, arithmetic),
    NUMERIC("=", 2, scm_num_eq, compare), NUMERIC("<", 2, scm_num_lt, compare),
    NUMERIC(">", 2, scm_num_gt, compare), NUMERIC("<=", 2, scm_num_le, compare),
    NUMERIC(">=", 2, scm_num_ge, compare),
    BINARY("quotient", scm_quotient), BINARY("remainder", scm_remainder),
    BINARY("modulo", scm_modulo), BINARY("expt", scm_expt),
    BINARY("max", scm_max), BINARY("min", scm_min),
    UNARY("abs", scm_abs), UNARY("floor", scm_floor), UNARY("ceiling", scm_ceiling),
    UNARY("round", scm_round), UNARY("truncate", scm_truncate), UNARY("sqrt", scm_sqrt),
    UNARY("sin", scm_sin), UNARY("cos", scm_cos), UNARY("tan", scm_tan),
    UNARY("number?", scm_numberp), UNARY("integer?", scm_integerp),
    UNARY("exact?", scm_exactp), UNARY("zero?", scm_zerop),
    UNARY("exact->inexact", scm_exact_to_inexact), UNARY("inexact->exact", scm_inexact_to_exact),
    UNARY("number->string", scm_number_to_string), UNARY("string->number", scm_string_to_number),
    UNARY("not", scm_not), UNARY("boolean?", scm_booleanp),
    UNARY("symbol?", scm_symbolp), UNARY("string?", scm_stringp),
    UNARY("procedure?", scm_procedurep), BINARY("eq?", scm_eq), BINARY("equal?", scm_equal),
    BINARY("cons", scm_cons), UNARY("car", scm_car), UNARY("cdr", scm_cdr),
    UNARY("pair?", scm_pairp), UNARY("null?", scm_nullp), UNARY("list?", scm_listp),
    UNARY("length", scm_length), UNARY("reverse", scm_reverse),
    BINARY("append", scm_append), BINARY("list-ref", scm_list_ref),
    {"list", 0, ARGUMENT_LIMIT, .variadic = list_values},
    UNARY("string-length", scm_string_length), BINARY("string=?", scm_string_eq),
    BINARY("string<?", scm_string_lt), UNARY("string-hash", scm_string_hash),
    {"make-comparator", 4, 4, .quaternary = scm_make_comparator},
    UNARY("make-hash-table", scm_make_hash_table), UNARY("hash-table?", scm_hash_tablep),
    BINARY("hash-table-contains?", scm_hash_table_contains),
    {"hash-table-ref/default", 3, 3, .ternary = scm_hash_table_ref_default},
    {"hash-table-set!", 1, ARGUMENT_LIMIT, .variadic = table_set},
    {"hash-table-delete!", 1, ARGUMENT_LIMIT, .variadic = table_delete},
    {"error", 1, ARGUMENT_LIMIT, .variadic = script_error}
};

static scm_val call_primitive(void *data, size_t argc, const scm_val *argv) {
    const primitive_t *primitive = data;
    if (argc < primitive->minimum || argc > primitive->maximum) {
        scm_runtime_error("%s: wrong number of arguments", primitive->name);
    }
    if (primitive->variadic) return primitive->variadic(data, argc, argv);
    if (primitive->unary) return primitive->unary(argv[0]);
    if (primitive->binary) return primitive->binary(argv[0], argv[1]);
    if (primitive->ternary) return primitive->ternary(argv[0], argv[1], argv[2]);
    return primitive->quaternary(argv[0], argv[1], argv[2], argv[3]);
}

static int preflight(const char *source, pscm_error *error) {
    size_t length = 0;
    while (length <= SOURCE_LIMIT && source[length]) length++;
    if (length > SOURCE_LIMIT) {
        snprintf(error->message, sizeof(error->message), "Scheme source exceeds 64 KiB");
        return 0;
    }
    lexer_t lexer;
    lexer_init(&lexer, source);
    unsigned nesting = 0;
    unsigned frames[DEPTH_LIMIT];
    unsigned frame_count = 0;
    unsigned prefixes = 0;
    for (;;) {
        token_t token = lexer_next(&lexer);
        if (token.type == TOK_EOF || token.type == TOK_ERROR) return 1;
        switch (token.type) {
            case TOK_QUOTE: case TOK_QUASIQUOTE: case TOK_UNQUOTE: case TOK_UNQUOTE_SPLICING:
                prefixes++;
                break;
            case TOK_LPAREN: case TOK_LBRACKET: case TOK_VECTOR_START: case TOK_BYTEVEC_START:
                if (frame_count == DEPTH_LIMIT) {
                    snprintf(error->message, sizeof(error->message), "Scheme source nesting limit exceeded");
                    return 0;
                }
                frames[frame_count++] = prefixes + 1;
                nesting += prefixes + 1;
                prefixes = 0;
                break;
            case TOK_RPAREN: case TOK_RBRACKET:
                if (frame_count) nesting -= frames[--frame_count];
                // Let the parser diagnose a mismatched delimiter.
                /* fall through */
            default:
                prefixes = 0;
        }
        if (nesting + prefixes > DEPTH_LIMIT) {
            snprintf(error->message, sizeof(error->message), "Scheme source nesting limit exceeded");
            return 0;
        }
    }
}

static int script_import(ast_node_t *node) {
    if (!ast_is_pair(node) || !named(ast_car(node), "import")) return 0;
    ast_node_t *libraries = ast_cdr(node);
    form_length(libraries, node);
    for (; ast_is_pair(libraries); libraries = ast_cdr(libraries)) {
        ast_node_t *library = ast_car(libraries);
        if (form_length(library, node) != 2 || !named(ast_car(library), "scheme")) {
            eval_error(library, "expected a supported Scheme library name");
        }
        ast_node_t *name = ast_car(ast_cdr(library));
        if (!named(name, "base") && !named(name, "write") && !named(name, "hash-table") && !named(name, "comparator")) {
            eval_error(library, "library is unavailable in the embedded evaluator");
        }
    }
    return 1;
}

struct pscm_handle {
    scm_val value;
    pscm_handle *next;
    pscm_handle **previous;
};

pscm_handle *pscm_retain(pscm_vm *vm, scm_val value) {
    pscm_handle *handle = malloc(sizeof(*handle));
    if (!handle) return NULL;
    handle->value = value;
    handle->previous = &vm->handles;
    handle->next = vm->handles;
    if (handle->next) handle->next->previous = &handle->next;
    vm->handles = handle;
    return handle;
}

void pscm_release(pscm_handle *handle) {
    if (!handle) return;
    *handle->previous = handle->next;
    if (handle->next) handle->next->previous = handle->previous;
    free(handle);
}

scm_val pscm_value(const pscm_handle *handle) { return handle->value; }

static void trace_roots(scm_marker_t *marker, void *data) {
    pscm_vm *vm = data;
    scm_mark_pointer(marker, vm->global);
    for (pscm_handle *handle = vm->handles; handle; handle = handle->next)
        scm_mark_value(marker, handle->value);
}

pscm_memory_stats pscm_vm_memory(const pscm_vm *vm) {
    return (pscm_memory_stats){vm->runtime.bytes, vm->source_forms};
}

int pscm_vm_collect(pscm_vm *vm) {
    if (vm->entries) return 0;
    scm_runtime_collect(&vm->runtime, trace_roots, vm);
    return 1;
}

void pscm_fail(const char *message) { scm_runtime_error("%s", message); }

int pscm_with_vm(pscm_vm *vm, pscm_native_fn function, void *context, size_t argc,
                 const scm_val *argv, scm_val *result, pscm_error *error) {
    scm_error_boundary_t boundary = {.message = error->message, .message_size = sizeof(error->message)};
    error->message[0] = 0;
    unsigned depth = vm->depth;
    form_t *caller_form = vm->current_form;
    scm_control_t caller_control = vm->runtime.control;
    scm_runtime_enter(&vm->runtime, &boundary);
    if (vm->entries++ == 0) vm->steps = vm->depth = 0;
    if (setjmp(boundary.jump)) {
        if (result) *result = SCM_VOID;
        vm->depth = depth;
        vm->current_form = caller_form;
        vm->runtime.control = caller_control;
        vm->entries--;
        scm_runtime_leave();
        return 0;
    }
    scm_val value = function(context, argc, argv);
    vm->current_form = caller_form;
    vm->entries--;
    scm_runtime_leave();
    if (result) *result = value;
    return 1;
}

typedef struct {
    const char *name;
    size_t minimum, maximum;
    pscm_native_fn function;
    void *context;
} native_t;

static scm_val invoke_native(void *data, size_t argc, const scm_val *argv) {
    native_t *native = data;
    if (argc < native->minimum || argc > native->maximum)
        scm_runtime_error("%s: wrong number of arguments", native->name);
    return native->function(native->context, argc, argv);
}

typedef struct {
    pscm_vm *vm;
    native_t native;
} registration_t;

static scm_val install_native(void *data, size_t argc, const scm_val *argv) {
    (void)argc; (void)argv;
    registration_t *request = data;
    size_t length = strlen(request->native.name) + 1;
    native_t *native = scm_session_alloc(sizeof(*native) + length);
    *native = request->native;
    char *name = (char *)(native + 1);
    memcpy(name, native->name, length);
    native->name = name;
    define(request->vm->global, name, managed_procedure(invoke_native, native));
    return SCM_VOID;
}

int pscm_register(pscm_vm *vm, const char *name, size_t minimum, size_t maximum,
                  pscm_native_fn function, void *context, pscm_error *error) {
    registration_t request = {vm, {name, minimum, maximum, function, context}};
    if (!name || !*name || !function || minimum > maximum) {
        snprintf(error->message, sizeof(error->message), "invalid native procedure declaration");
        return 0;
    }
    return pscm_with_vm(vm, install_native, &request, 0, NULL, NULL, error);
}

static scm_val write_value(void *stream, size_t argc, const scm_val *argv) {
    (void)argc;
    pscm_write_value(stream, argv[0]);
    return SCM_VOID;
}

static scm_val write_string(void *stream, size_t argc, const scm_val *argv) {
    (void)argc;
    if (!scm_is_string(argv[0])) pscm_fail("write-string: expected a string");
    scm_string_t *s = scm_to_ptr(argv[0]);
    fwrite(s->data, 1, s->length, stream);
    return SCM_VOID;
}

static scm_val display_value(void *stream, size_t argc, const scm_val *argv) {
    if (scm_is_string(argv[0])) return write_string(stream, argc, argv);
    if (scm_is_char(argv[0])) {
        scm_char_t *ch = scm_to_ptr(argv[0]);
        fputc((int)ch->codepoint, stream);
        return SCM_VOID;
    }
    return write_value(stream, argc, argv);
}

static scm_val newline(void *stream, size_t argc, const scm_val *argv) {
    (void)argc; (void)argv;
    fputc('\n', stream);
    return SCM_VOID;
}

static scm_val initialize(void *data, size_t argc, const scm_val *argv) {
    (void)argc; (void)argv;
    pscm_vm *vm = data;
    vm->global = make_environment(NULL);
    for (size_t i = 0; i < sizeof(primitives) / sizeof(*primitives); i++)
        define(vm->global, primitives[i].name, scm_make_array_proc(call_primitive, (void *)&primitives[i]));
    registration_t outputs[] = {
        {vm, {"write", 1, 1, write_value, vm->output}},
        {vm, {"display", 1, 1, display_value, vm->output}},
        {vm, {"write-string", 1, 1, write_string, vm->output}},
        {vm, {"newline", 0, 0, newline, vm->output}}
    };
    for (size_t i = 0; i < sizeof(outputs) / sizeof(*outputs); i++) install_native(&outputs[i], 0, NULL);
    return SCM_VOID;
}

pscm_vm *pscm_vm_create(FILE *output, pscm_error *error) {
    pscm_vm *vm = calloc(1, sizeof(*vm));
    if (!vm) {
        snprintf(error->message, sizeof(error->message), "Out of memory");
        return NULL;
    }
    vm->output = output ? output : stdout;
    vm->budget = STEP_LIMIT;
    if (!pscm_with_vm(vm, initialize, vm, 0, NULL, NULL, error)) {
        pscm_vm_destroy(vm);
        return NULL;
    }
    return vm;
}

void pscm_vm_set_budget(pscm_vm *vm, unsigned steps) {
    vm->budget = steps;
}

void pscm_vm_set_interrupt(pscm_vm *vm, int (*poll)(void *), void *context) {
    vm->interrupt = poll;
    vm->interrupt_context = context;
}

static void free_forms(pscm_vm *vm, form_t *forms) {
    while (forms) {
        form_t *next = forms->next;
        forms->next = NULL;
        release_form(vm, forms);
        forms = next;
    }
}

void pscm_vm_destroy(pscm_vm *vm) {
    if (!vm) return;
    while (vm->handles) pscm_release(vm->handles);
    scm_runtime_clear(&vm->runtime);
    free(vm);
}

typedef struct { pscm_vm *vm; form_t *forms; } evaluation_t;

static scm_val evaluate_forms(void *data, size_t argc, const scm_val *argv) {
    (void)argc; (void)argv;
    evaluation_t *request = data;
    pscm_vm *vm = request->vm;
    scm_val value = SCM_VOID;
    for (form_t *form = request->forms; form; form = form->next) {
        vm->current_form = form;
        if (!script_import(form->node)) value = evaluate(vm, vm->global, form->node);
    }
    return value;
}

pscm_status pscm_eval(pscm_vm *vm, const char *filename, const char *source,
                      scm_val *result, pscm_error *error) {
    if (result) *result = SCM_VOID;
    error->message[0] = 0;
    if (!preflight(source, error)) return PSCM_ERROR;
    parser_t parser;
    parser_init(&parser, source, filename);
    form_t *forms = NULL;
    form_t **tail = &forms;
    while (parser.current.type != TOK_EOF) {
        ast_node_t *node = parser_parse(&parser);
        if (!node || parser.had_error) {
            ast_free(node);
            free_forms(vm, forms);
            int more = parser.current.type == TOK_EOF ||
                (parser.current.type == TOK_ERROR && strncmp(parser.current.start, "Unterminated", 12) == 0);
            snprintf(error->message, sizeof(error->message), "%s:%d:%d: %s", filename,
                     parser.current.line, parser.current.column, more ? "unfinished form" : "invalid datum");
            return more ? PSCM_INCOMPLETE : PSCM_ERROR;
        }
        form_t *form = calloc(1, sizeof(*form));
        if (!form) {
            ast_free(node);
            free_forms(vm, forms);
            snprintf(error->message, sizeof(error->message), "Out of memory");
            return PSCM_ERROR;
        }
        form->node = node;
        form->owners = 1;
        vm->source_forms++;
        *tail = form;
        tail = &form->next;
    }
    if (!forms) return PSCM_OK;
    evaluation_t request = {vm, forms};
    int ok = pscm_with_vm(vm, evaluate_forms, &request, 0, NULL, result, error);
    free_forms(vm, forms);
    return ok ? PSCM_OK : PSCM_ERROR;
}

int pscm_lookup(pscm_vm *vm, const char *name, scm_val *value, pscm_error *error) {
    binding_t *binding = lookup(vm->global, name);
    if (!binding) {
        snprintf(error->message, sizeof(error->message), "unbound variable: %s", name);
        return 0;
    }
    error->message[0] = 0;
    *value = binding->value;
    return 1;
}

static scm_val call_value(void *data, size_t argc, const scm_val *argv) {
    return scm_call_array(*(scm_val *)data, argc, argv);
}

int pscm_call(pscm_vm *vm, scm_val procedure, size_t argc, const scm_val *argv,
              scm_val *result, pscm_error *error) {
    return pscm_with_vm(vm, call_value, &procedure, argc, argv, result, error);
}
