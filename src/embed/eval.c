#include "internal.h"
#include "compiler/features.h"
#include "runtime/prims.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void pscm_eval_error(ast_node_t *node, const char *message) {
    scm_runtime_error("%s:%d:%d: %s", node->filename ? node->filename : "<source>", node->line, node->column, message);
}

static void trace_environment(scm_marker_t *marker, void *data) {
    environment_t *env = data;
    scm_mark_pointer(marker, env->parent);
    scm_mark_pointer(marker, env->definition_site);
    scm_mark_pointer(marker, env->bindings);
}

static void trace_binding(scm_marker_t *marker, void *data) {
    binding_t *binding = data;
    scm_mark_value(marker, binding->value);
    scm_mark_pointer(marker, binding->origin);
    scm_mark_pointer(marker, binding->transformer);
    scm_mark_pointer(marker, binding->next);
}

environment_t *pscm_make_environment(environment_t *parent) {
    environment_t *env = scm_session_object(sizeof(*env), trace_environment, NULL);
    env->parent = parent;
    return env;
}

void pscm_release_environment(environment_t *env) {
    if (env->captured) return;
    while (env->bindings) {
        binding_t *binding = env->bindings;
        env->bindings = binding->next;
        scm_session_free(binding);
    }
    scm_session_free(env);
}

/* The VM's two persistent outer scopes hold hundreds of names. Lexical
   scopes stay small and keep their original list representation. */
enum { GLOBAL_BUCKETS = 256 };

static environment_t *make_global_environment(environment_t *parent) {
    environment_t *env = scm_session_object(sizeof(*env) + GLOBAL_BUCKETS * sizeof(binding_t *),
                                             trace_environment, NULL);
    env->parent = parent;
    env->buckets = (binding_t **)(env + 1);
    return env;
}

static unsigned binding_bucket(const char *name) {
    uint32_t hash = 2166136261u;
    for (const unsigned char *p = (const unsigned char *)name; *p; ++p)
        hash = (hash ^ *p) * 16777619u;
    return hash % GLOBAL_BUCKETS;
}

void pscm_link_binding(environment_t *env, binding_t *binding) {
    binding->next = env->bindings;
    env->bindings = binding;
    if (env->buckets) {
        binding_t **head = &env->buckets[binding_bucket(binding->name)];
        binding->bucket_next = *head;
        *head = binding;
    }
}

static binding_t *local_binding(environment_t *env, const char *name) {
    if (env->buckets) {
        for (binding_t *b = env->buckets[binding_bucket(name)]; b; b = b->bucket_next)
            if (!strcmp(b->name, name)) return b;
    } else {
        for (binding_t *b = env->bindings; b; b = b->next)
            if (!strcmp(b->name, name)) return b;
    }
    return NULL;
}

binding_t *pscm_find_binding(environment_t *env, const char *name) {
    for (; env; env = env->parent) {
        binding_t *b = local_binding(env, name);
        if (b) return b;
    }
    return NULL;
}

// A transformer's introduced definition belongs to the expansion that gave
// it its lexical key. A name supplied by the caller belongs to the caller.
environment_t *pscm_definition_scope(environment_t *env, const char *name) {
    while (env->definition_site) {
        if (name && (unsigned char)name[0] == 0xff && local_binding(env, name)) break;
        env = env->parent;
    }
    return env;
}

static void check_definition(environment_t *env, binding_t *old) {
    if (env->immutable) scm_runtime_error("cannot define in an immutable environment");
    if (old && old->origin && !(env->definition_site && (unsigned char)old->name[0] == 0xff))
        scm_runtime_error("cannot redefine imported binding %s", old->name);
}

static void replace_value(binding_t *binding, scm_val value) {
    binding->origin = NULL;
    binding->introduced_from = NULL;
    binding->writable_alias = 0;
    binding->syntax = NULL;
    binding->transformer = NULL;
    binding->uninitialized = 0;
    if (binding->compiled_slot) *binding->compiled_slot = value;
    else binding->value = value;
}

binding_t *pscm_define(environment_t *env, const char *name, scm_val value) {
    binding_t *binding = local_binding(env, name);
    check_definition(env, binding);
    if (binding) {
        replace_value(binding, value);
        return binding;
    }
    size_t size = strlen(name) + 1;
    binding = scm_session_object(sizeof(*binding) + size, trace_binding, NULL);
    memcpy(binding->name, name, size);
    binding->value = value;
    pscm_link_binding(env, binding);
    return binding;
}

void pscm_reserve_definition(environment_t *env, ast_node_t *name, ast_node_t *source) {
    if (!ast_is_symbol(name)) pscm_eval_error(source, "expected an internal definition name");
    const char *key = identifier_key(name);
    environment_t *dest = pscm_definition_scope(env, key);
    binding_t *previous = local_binding(dest, key);
    if (previous && !previous->introduced_from)
        pscm_eval_error(name, "duplicate internal definition");
    pscm_define(dest, key, SCM_VOID)->uninitialized = 1;
}

// Validate the whole group before publishing. The commit only moves prepared
// cells or updates existing locations already captured by closures.
void pscm_publish_definitions(environment_t *env, environment_t *prepared) {
    for (binding_t *b = prepared->bindings; b; b = b->next) {
        environment_t *dest = pscm_definition_scope(env, b->name);
        check_definition(dest, local_binding(dest, b->name));
    }
    while (prepared->bindings) {
        binding_t *b = prepared->bindings;
        prepared->bindings = b->next;
        environment_t *dest = pscm_definition_scope(env, b->name);
        binding_t *old = local_binding(dest, b->name);
        if (old) {
            replace_value(old, b->value);
            scm_session_free(b);
        } else {
            pscm_link_binding(dest, b);
        }
    }
    pscm_release_environment(prepared);
}

size_t pscm_form_length(ast_node_t *items, ast_node_t *source) {
    size_t count = 0;
    for (; ast_is_pair(items); items = ast_cdr(items)) count++;
    if (!ast_is_nil(items)) pscm_eval_error(source, "expected a proper form");
    return count;
}

void pscm_release_form(pscm_vm *vm, form_t *form) {
    if (--form->owners) return;
    ast_free(form->node);
    syntax_clear(&form->expansion);
    if (form->use_form) pscm_release_form(vm, form->use_form);
    if (form->definition_form) pscm_release_form(vm, form->definition_form);
    free(form);
    vm->source_forms--;
}

scm_val pscm_managed_procedure(scm_array_proc_t function, void *data) {
    scm_val value = scm_make_array_proc(function, data);
    ((scm_closure_t *)scm_to_ptr(value))->header.flags |= SCM_CLOSURE_MANAGED_DATA;
    return value;
}

int pscm_named(ast_node_t *node, const char *name) {
    return ast_symbol_named(node, name);
}

static scm_val read_datum(void *data, size_t argc, const scm_val *argv) {
    (void)data;
    if (argc > 1) scm_runtime_error("read: expected zero or one argument");
    return argc ? scm_read(1, argv[0]) : scm_read(0);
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

void pscm_trace_roots(scm_marker_t *marker, void *data) {
    pscm_vm *vm = data;
    scm_mark_pointer(marker, vm->global);
    scm_mark_pointer(marker, vm->builtins);
    scm_mark_pointer(marker, vm->extent);
    scm_mark_value(marker, vm->exit_value);
    for (size_t i = 0; i < 3; i++) scm_mark_value(marker, vm->port_parameters[i]);
    for (vm_boundary_t *b = vm->boundaries; b; b = b->previous) scm_mark_control(marker, &b->control);
    for (scm_val *const *p = vm->compiled_roots; p && *p; p++) scm_mark_value(marker, **p);
    if (vm->gc_entry) {
        scm_mark_value(marker, vm->gc_entry->proc);
        for (size_t i = 0; i < vm->gc_entry->argc; i++) scm_mark_value(marker, vm->gc_entry->argv[i]);
    }
    scm_mark_pointer(marker, vm->libraries);
    scm_mark_value(marker, vm->command_line_reversed);
    scm_mark_value(marker, vm->environment_reversed);
    for (pscm_handle *handle = vm->handles; handle; handle = handle->next)
        scm_mark_value(marker, handle->value);
}

pscm_memory_stats pscm_vm_memory(const pscm_vm *vm) {
    return (pscm_memory_stats){vm->runtime.bytes, vm->source_forms - vm->builtin_forms};
}

void pscm_schedule_gc(pscm_vm *vm) {
    vm->gc_next = vm->gc_interval > SIZE_MAX - vm->runtime.bytes
                      ? SIZE_MAX : vm->runtime.bytes + vm->gc_interval;
}

int pscm_vm_set_gc_interval(pscm_vm *vm, size_t bytes) {
    if (vm->entries) return 0;
    vm->gc_interval = bytes;
    pscm_schedule_gc(vm);
    return 1;
}

int pscm_vm_collect(pscm_vm *vm) {
    if (vm->entries) return 0;
    scm_runtime_collect(&vm->runtime, pscm_trace_roots, vm);
    pscm_schedule_gc(vm);
    return 1;
}

void pscm_fail(const char *message) { scm_runtime_error("%s", message); }

static int exit_pending(const pscm_vm *vm) {
    return vm->exit_status == PSCM_EXIT || vm->exit_status == PSCM_EMERGENCY_EXIT;
}

static void check_exit(const pscm_vm *vm) {
    if (exit_pending(vm)) scm_runtime_error("Scheme requested exit");
}

int pscm_with_vm(pscm_vm *vm, pscm_native_fn function, void *context, size_t argc,
                 const scm_val *argv, scm_val *result, pscm_error *error) {
    scm_error_boundary_t boundary = {.message = error->message, .message_size = sizeof(error->message),
                                     .condition = &error->condition, .has_condition = &error->has_condition};
    unsigned import_depth = vm->import_depth;
    form_t *caller_form = vm->current_form;
    vm_boundary_t caller = {vm->runtime.control, vm->boundaries};
    vm->boundaries = &caller;
    scm_runtime_enter(&vm->runtime, &boundary);
    if (vm->entries++ == 0) { vm->steps = 0; vm->interrupted = 0; }
    if (setjmp(boundary.jump)) {
        if (result) *result = SCM_VOID;
        vm->import_depth = import_depth;
        vm->current_form = caller_form;
        vm->runtime.control = caller.control;
        error->status = PSCM_ERROR;
        error->exit_value = SCM_VOID;
        if (exit_pending(vm)) {
            error->status = vm->exit_status;
            error->exit_value = vm->exit_value;
            error->has_condition = 0;
            error->condition = SCM_VOID;
            if (vm->entries == 1) {
                vm->exit_status = PSCM_OK;
                vm->exit_value = SCM_VOID;
            }
        }
        vm->boundaries = caller.previous;
        vm->entries--;
        scm_runtime_leave();
        return 0;
    }
    check_exit(vm);
    scm_val value = function(context, argc, argv);
    check_exit(vm);
    vm->current_form = caller_form;
    vm->boundaries = caller.previous;
    vm->entries--;
    scm_runtime_leave();
    if (result) *result = value;
    *error = (pscm_error){.status = PSCM_OK, .exit_value = SCM_VOID};
    return 1;
}

typedef struct {
    pscm_vm *vm;
    const char *name;
    size_t minimum, maximum;
    pscm_native_fn function;
    void *context;
} native_t;

static scm_val invoke_native(void *data, size_t argc, const scm_val *argv) {
    native_t *native = data;
    if (argc < native->minimum || argc > native->maximum)
        scm_runtime_error("%s: wrong number of arguments", native->name);
    scm_val value = native->function(native->context, argc, argv);
    check_exit(native->vm);
    return value;
}

static scm_val install_native(void *data, size_t argc, const scm_val *argv) {
    (void)argc; (void)argv;
    native_t *request = data;
    size_t length = strlen(request->name) + 1;
    native_t *native = scm_session_alloc(sizeof(*native) + length);
    *native = *request;
    char *name = (char *)(native + 1);
    memcpy(name, native->name, length);
    native->name = name;
    pscm_define(request->vm->global, name, pscm_managed_procedure(invoke_native, native));
    return SCM_VOID;
}

int pscm_register(pscm_vm *vm, const char *name, size_t minimum, size_t maximum,
                  pscm_native_fn function, void *context, pscm_error *error) {
    native_t request = {vm, name, minimum, maximum, function, context};
    if (!name || !*name || !function || minimum > maximum) {
        *error = (pscm_error){.status = PSCM_ERROR, .exit_value = SCM_VOID};
        snprintf(error->message, sizeof(error->message), "invalid native procedure declaration");
        return 0;
    }
    return pscm_with_vm(vm, install_native, &request, 0, NULL, NULL, error);
}

static scm_val request_exit(pscm_vm *vm, pscm_status status, scm_val value) {
    vm->exit_status = status;
    vm->exit_value = value;
    scm_runtime_error("Scheme requested exit");
}

static scm_val normal_exit(void *vm, size_t argc, const scm_val *argv) {
    return request_exit(vm, PSCM_EXIT, argc ? argv[0] : SCM_TRUE);
}

typedef struct {
    pscm_vm *vm;
    const char *const *argv;
    const char *const *envp;
} process_context_t;

static scm_val configure_process(void *data, size_t argc, const scm_val *unused) {
    (void)argc; (void)unused;
    process_context_t *context = data;
    if (!context->argv || !context->argv[0]) scm_runtime_error("command line requires a program name");
    scm_val arguments = SCM_NIL, environment = SCM_NIL;
    for (const char *const *arg = context->argv; *arg; arg++) {
        arguments = scm_cons(scm_make_string(*arg, strlen(*arg)), arguments);
    }
    for (const char *const *entry = context->envp; entry && *entry; entry++) {
        // Windows also supplies per-drive names such as "=C:".
        const char *name_start = *entry;
        const char *equals = strchr(name_start[0] == '=' ? name_start + 1 : name_start, '=');
        if (!equals || equals == *entry) scm_runtime_error("expected a NAME=VALUE environment entry");
        scm_val name = scm_make_string(*entry, (size_t)(equals - *entry));
        scm_val value = scm_make_string(equals + 1, strlen(equals + 1));
        environment = scm_cons(scm_cons(name, value), environment);
    }
    context->vm->command_line_reversed = arguments;
    context->vm->environment_reversed = environment;
    return SCM_VOID;
}

int pscm_vm_set_process_context(pscm_vm *vm, const char *const *argv,
                                const char *const *envp, pscm_error *error) {
    process_context_t context = {vm, argv, envp};
    return pscm_with_vm(vm, configure_process, &context, 0, NULL, NULL, error);
}

static scm_val command_line(void *context, size_t argc, const scm_val *argv) {
    (void)argc; (void)argv;
    pscm_vm *vm = context;
    return scm_reverse(vm->command_line_reversed);
}

static scm_val environment_variable(void *context, size_t argc, const scm_val *argv) {
    (void)argc;
    pscm_vm *vm = context;
    if (!scm_is_string(argv[0])) scm_runtime_error("get-environment-variable: expected a string");
    for (scm_val p = vm->environment_reversed; scm_is_pair(p); p = scm_cdr(p)) {
        scm_val entry = scm_car(p);
#ifdef _WIN32
        int matches = scm_is_truthy(scm_string_ci_eq(scm_car(entry), argv[0]));
#else
        int matches = scm_is_truthy(scm_string_eq(scm_car(entry), argv[0]));
#endif
        if (matches) return scm_string_copy(scm_cdr(entry));
    }
    return SCM_FALSE;
}

static scm_val environment_variables(void *context, size_t argc, const scm_val *argv) {
    (void)argc; (void)argv;
    pscm_vm *vm = context;
    scm_val result = SCM_NIL;
    for (scm_val p = vm->environment_reversed; scm_is_pair(p); p = scm_cdr(p)) {
        scm_val entry = scm_car(p);
        scm_val name = scm_string_copy(scm_car(entry));
        scm_val value = scm_string_copy(scm_cdr(entry));
        result = scm_cons(scm_cons(name, value), result);
    }
    return result;
}

static scm_val emergency_exit(void *vm, size_t argc, const scm_val *argv) {
    return request_exit(vm, PSCM_EMERGENCY_EXIT, argc ? argv[0] : SCM_TRUE);
}

typedef struct {
    pscm_vm *vm;
    FILE *input, *output, *diagnostics;
} vm_streams_t;

static scm_val initialize(void *data, size_t argc, const scm_val *argv) {
    (void)argc; (void)argv;
    vm_streams_t *streams = data;
    pscm_vm *vm = streams->vm;
    int flags = SCM_PORT_TEXTUAL | SCM_PORT_BORROWED;
    vm->runtime.input_port = scm_make_port(streams->input, flags | SCM_PORT_INPUT, "<input>");
    vm->runtime.output_port = scm_make_port(streams->output, flags | SCM_PORT_OUTPUT, "<output>");
    vm->runtime.error_port = scm_make_port(streams->diagnostics, flags | SCM_PORT_OUTPUT, "<error>");
    vm->global = make_global_environment(NULL);
    static const char program[] = "plague-scheme";
    vm->command_line_reversed = scm_cons(scm_make_string(program, sizeof(program) - 1), SCM_NIL);
    vm->environment_reversed = SCM_NIL;
    for (int i = 0; i < SCM_BUILTIN_COUNT; i++)
        pscm_define(vm->global, scm_builtin_name(i), scm_builtin_procedure(i));
    pscm_define(vm->global, "read", scm_make_array_proc(read_datum, NULL));
    native_t builtins[] = {
        {vm, "command-line", 0, 0, command_line, vm},
        {vm, "get-environment-variable", 1, 1, environment_variable, vm},
        {vm, "get-environment-variables", 0, 0, environment_variables, vm},
        {vm, "exit", 0, 1, normal_exit, vm},
        {vm, "emergency-exit", 0, 1, emergency_exit, vm}
    };
    for (size_t i = 0; i < sizeof(builtins) / sizeof(*builtins); i++) {
        install_native(&builtins[i], 0, NULL);
    }
    pscm_install_control(vm);
    pscm_install_environments(vm);
    static const char *const syntax[] = {"quote",
                                         "if",
                                         "begin",
                                         "and",
                                         "or",
                                         "lambda",
                                         "define",
                                         "set!",
                                         "let",
                                         "let*",
                                         "letrec",
                                         "letrec*",
                                         "let-values",
                                         "let*-values",
                                         "parameterize",
                                         "guard",
                                         "case",
                                         "cond",
                                         "else",
                                         "=>",
                                         "define-values",
                                         "delay",
                                         "delay-force",
                                         "define-record-type",
                                         "define-syntax",
                                         "case-lambda",
                                         "syntax-error",
                                         "_",
                                         "...",
                                         "unquote",
                                         "unquote-splicing",
                                         "let-syntax",
                                         "letrec-syntax",
                                         "syntax-rules",
                                         "include",
                                         "include-ci",
                                         "cond-expand"};
    for (size_t i = 0; i < sizeof(syntax) / sizeof(*syntax); i++)
        pscm_define(vm->global, syntax[i], SCM_VOID)->syntax = syntax[i];
    static const char derived[] =
#include "derived.inc"
        ;
    pscm_error error;
    if (pscm_eval(vm, "<standard library>", derived, NULL, &error) != PSCM_OK)
        scm_runtime_error("standard library initialization: %s", error.message);
    vm->builtin_forms = vm->source_forms;
    vm->builtins = vm->global;
    for (binding_t *b = vm->builtins->bindings; b; b = b->next)
        b->builtin = 1;
    vm->global = make_global_environment(vm->builtins);
    return SCM_VOID;
}

pscm_vm *pscm_vm_create(FILE *output, pscm_error *error) {
    return pscm_vm_create_with_ports(NULL, output, NULL, error);
}

pscm_vm *pscm_vm_create_with_ports(FILE *input, FILE *output, FILE *diagnostics, pscm_error *error) {
    pscm_vm *vm = calloc(1, sizeof(*vm));
    if (!vm) {
        *error = (pscm_error){.status = PSCM_ERROR, .exit_value = SCM_VOID};
        snprintf(error->message, sizeof(error->message), "Out of memory");
        return NULL;
    }
    vm_streams_t streams = {vm, input ? input : stdin, output ? output : stdout, diagnostics ? diagnostics : stderr};
    vm->budget = STEP_LIMIT;
    if (!pscm_with_vm(vm, initialize, &streams, 0, NULL, NULL, error)) {
        pscm_vm_destroy(vm);
        return NULL;
    }
    return vm;
}

int pscm_vm_set_host_services(pscm_vm *vm, const scm_host_services_t *services) {
    if (vm->entries)
        return 0;
    scm_host_services_t s = services ? *services : (scm_host_services_t){0};
    if (!!s.open != !!s.exists || !!s.open != !!s.remove ||
        (s.jiffies ? s.jiffies_per_second <= 0 || s.jiffies_per_second > SCM_FIXNUM_MAX
                   : s.jiffies_per_second != 0))
        return 0;
    vm->runtime.services = s;
    return 1;
}

void pscm_vm_set_budget(pscm_vm *vm, unsigned steps) { vm->budget = steps; }

void pscm_vm_set_interrupt(pscm_vm *vm, int (*poll)(void *), void *context) {
    vm->interrupt = poll;
    vm->interrupt_context = context;
}

static void free_forms(pscm_vm *vm, form_t *forms) {
    while (forms) {
        form_t *next = forms->next;
        forms->next = NULL;
        pscm_release_form(vm, forms);
        forms = next;
    }
}

void pscm_vm_destroy(pscm_vm *vm) {
    if (!vm) return;
    while (vm->handles) pscm_release(vm->handles);
    scm_runtime_clear(&vm->runtime);
    free(vm);
}

typedef struct { pscm_vm *vm; environment_t *scope; form_t *forms; } evaluation_t;

/* Only an outer evaluator invocation can describe all live Scheme values.
   Native reentry keeps its C temporaries until control returns to this entry. */
static int enter_evaluator(pscm_vm *vm, pscm_native_fn function, void *context, scm_val procedure,
                           size_t argc, const scm_val *argv, scm_val *result, pscm_error *error) {
    if (vm->entries || !vm->gc_interval ||
        (procedure != SCM_VOID && !pscm_is_machine_procedure(procedure)))
        return pscm_with_vm(vm, function, context, argc, argv, result, error);
    vm_call_roots_t roots = {procedure, argc, argv};
    vm->gc_entry = &roots;
    int ok = pscm_with_vm(vm, function, context, argc, argv, result, error);
    vm->gc_entry = NULL;
    return ok;
}

static scm_val evaluate_forms(void *data, size_t argc, const scm_val *argv) {
    (void)argc;
    (void)argv;
    evaluation_t *request = data;
    environment_t *scope = request->scope;
    if (!scope) {
        form_t *first = request->forms;
        while (first && ast_is_pair(first->node) && pscm_named(ast_car(first->node), "define-library"))
            first = first->next;
        scope = first && ast_is_pair(first->node) && pscm_named(ast_car(first->node), "import")
                    ? pscm_make_environment(NULL)
                    : request->vm->global;
    }
    return pscm_evaluate_forms(request->vm, scope, request->forms);
}

form_t *pscm_own_form(pscm_vm *vm, ast_node_t *node, const char *filename) {
    if (!filename) filename = "<unknown>";
    size_t length = strlen(filename) + 1;
    form_t *form = calloc(1, sizeof(*form) + length);
    if (form) {
        memcpy(form->filename, filename, length);
        form->node = node;
        form->owners = 1;
        vm->source_forms++;
    }
    return form;
}

static pscm_status parse_source(pscm_vm *vm, const char *filename, const char *source, int fold_case,
                                form_t **out, pscm_error *error) {
    *out = NULL;
    if (!preflight(source, error))
        return PSCM_ERROR;
    parser_t parser;
    parser_init_case(&parser, source, filename, fold_case);
    form_t *forms = NULL;
    form_t **tail = &forms;
    while (parser.current.type != TOK_EOF) {
        form_t *form = pscm_own_form(vm, NULL, filename);
        if (!form) {
            free_forms(vm, forms);
            snprintf(error->message, sizeof(error->message), "Out of memory");
            return PSCM_ERROR;
        }
        parser.filename = form->filename;
        form->node = parser_parse(&parser);
        if (!form->node || parser.had_error) {
            pscm_release_form(vm, form);
            if (!parser.had_error && parser.current.type == TOK_EOF)
                break;
            free_forms(vm, forms);
            snprintf(error->message, sizeof(error->message), "%s", parser.error_message);
            error->status = parser.incomplete ? PSCM_INCOMPLETE : PSCM_ERROR;
            return error->status;
        }
        *tail = form;
        tail = &form->next;
    }
    *out = forms;
    return PSCM_OK;
}

static pscm_status eval_source(pscm_vm *vm, environment_t *scope, const char *filename, const char *source,
                               int fold_case, scm_val *result, pscm_error *error) {
    if (result)
        *result = SCM_VOID;
    *error = (pscm_error){.status = PSCM_ERROR, .exit_value = SCM_VOID};
    form_t *forms = NULL;
    pscm_status parsed = parse_source(vm, filename, source, fold_case, &forms, error);
    if (parsed != PSCM_OK)
        return parsed;
    if (!forms) {
        error->status = PSCM_OK;
        return PSCM_OK;
    }
    evaluation_t request = {vm, scope, forms};
    int ok = enter_evaluator(vm, evaluate_forms, &request, SCM_VOID, 0, NULL, result, error);
    free_forms(vm, forms);
    return ok ? PSCM_OK : error->status;
}

pscm_status pscm_eval(pscm_vm *vm, const char *filename, const char *source, scm_val *result,
                      pscm_error *error) {
    return eval_source(vm, vm->global, filename, source, 0, result, error);
}

pscm_status pscm_eval_program(pscm_vm *vm, const char *filename, const char *source, scm_val *result,
                              pscm_error *error) {
    return eval_source(vm, NULL, filename, source, 0, result, error);
}

void pscm_vm_set_include_resolver(pscm_vm *vm, pscm_include_resolver resolve, void *context) {
    vm->include_resolver = resolve;
    vm->include_context = context;
}

form_t *pscm_load_forms(pscm_vm *vm, scm_val path) {
    const char *name = scm_file_path(path), *filename = name, *source = NULL;
    const char *caller = vm->current_form ? vm->current_form->filename : "<host>";
    char *buf = NULL;
    if (vm->include_resolver) {
        if (!vm->include_resolver(vm->include_context, caller, name, &filename, &source) || !source ||
            !filename)
            scm_io_error(SCM_FILE_ERROR, "cannot resolve load source", path);
    } else {
        scm_val port = scm_open_input_file(path);
        buf = scm_session_alloc(SOURCE_LIMIT + 1);
        scm_port_t *in = scm_to_ptr(port);
        size_t used = fread(buf, 1, SOURCE_LIMIT + 1, in->file);
        int failed = ferror(in->file);
        scm_close_port(port);
        if (failed)
            scm_io_error(SCM_FILE_ERROR, "cannot read load source", path);
        if (used > SOURCE_LIMIT || memchr(buf, 0, used))
            scm_io_error(SCM_READ_ERROR, "invalid or oversized load source", path);
        buf[used] = 0;
        source = buf;
    }
    pscm_error error = {0};
    form_t *forms = NULL;
    pscm_status status = parse_source(vm, filename, source, 0, &forms, &error);
    if (buf)
        scm_session_free(buf);
    if (status != PSCM_OK)
        scm_io_error(SCM_READ_ERROR, error.message, path);
    return forms;
}

static const char *resolve_include(pscm_vm *vm, ast_node_t *path, const char **filename) {
    if (path->type != AST_STRING || memchr(path->value.string.data, 0, path->value.string.length))
        pscm_eval_error(path, "expected include path string");
    const char *source = NULL, *caller = vm->current_form->filename;
    if (!vm->include_resolver || !vm->include_resolver(vm->include_context, caller,
            path->value.string.data, filename, &source) || !*filename || !source)
        scm_runtime_error("%s:%d:%d: cannot resolve include %s", caller,
                          path->line, path->column, path->value.string.data);
    return source;
}

form_t *pscm_include_forms(pscm_vm *vm, ast_node_t *path, int fold_case) {
    const char *filename = NULL;
    const char *source = resolve_include(vm, path, &filename);
    form_t *forms;
    pscm_error error = {0};
    if (parse_source(vm, filename, source, fold_case, &forms, &error) != PSCM_OK)
        scm_runtime_error("include %s: %s", path->value.string.data, error.message);
    return forms;
}

scm_val pscm_evaluate_include(pscm_vm *vm, environment_t *env, ast_node_t *form, int fold_case) {
    ast_node_t *files = ast_cdr(form);
    if (!pscm_form_length(files, form)) pscm_eval_error(form, "include expects at least one path");
    scm_val value = SCM_VOID;
    if (++vm->import_depth > 32) pscm_eval_error(form, "include depth exceeded");
    for (; ast_is_pair(files); files = ast_cdr(files)) {
        ast_node_t *path = ast_car(files);
        const char *filename = NULL;
        const char *source = resolve_include(vm, path, &filename);
        pscm_error error;
        if (eval_source(vm, env, filename, source, fold_case, &value, &error) != PSCM_OK) {
            if (error.has_condition) scm_unhandled_condition(error.condition, error.message);
            scm_runtime_error("include %s: %s", path->value.string.data, error.message);
        }
    }
    vm->import_depth--;
    return value;
}

int pscm_lookup(pscm_vm *vm, const char *name, scm_val *value, pscm_error *error) {
    binding_t *binding = pscm_find_binding(vm->global, name);
    *error = (pscm_error){.status = binding ? PSCM_OK : PSCM_ERROR, .exit_value = SCM_VOID};
    if (!binding) {
        snprintf(error->message, sizeof(error->message), "unbound variable: %s", name);
        return 0;
    }
    if (binding->origin) binding = binding->origin;
    if (binding->syntax || binding->transformer) {
        error->status = PSCM_ERROR;
        snprintf(error->message, sizeof(error->message), "expected a value, found syntax: %s", name);
        return 0;
    }
    *value = binding->compiled_slot ? *binding->compiled_slot : binding->value;
    return 1;
}

static scm_val call_value(void *data, size_t argc, const scm_val *argv) {
    return scm_call_array(*(scm_val *)data, argc, argv);
}

int pscm_call(pscm_vm *vm, scm_val procedure, size_t argc, const scm_val *argv,
              scm_val *result, pscm_error *error) {
    return enter_evaluator(vm, call_value, &procedure, procedure, argc, argv, result, error);
}
