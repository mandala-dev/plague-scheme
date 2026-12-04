#include "internal.h"
#include "compiler/features.h"
#include "runtime/prims.h"
#include <string.h>

typedef struct vm_library {
    struct vm_library *next;
    pscm_vm *vm;
    scm_val name;
    form_t *form;
    environment_t *exports;
    int initializing;
    const pscm_compiled_slot *compiled;
} vm_library_t;

void pscm_vm_set_library_resolver(pscm_vm *vm, pscm_library_resolver resolve, void *context) {
    vm->resolver = resolve;
    vm->resolver_context = context;
}

static void trace_library(scm_marker_t *marker, void *data) {
    vm_library_t *lib = data;
    scm_mark_pointer(marker, lib->next);
    scm_mark_pointer(marker, lib->exports);
    scm_mark_value(marker, lib->name);
}

static void dispose_library(void *data) {
    vm_library_t *lib = data;
    if (lib->form) pscm_release_form(lib->vm, lib->form);
}

static scm_val library_name(ast_node_t *node) {
    if (!pscm_form_length(node, node)) pscm_eval_error(node, "expected a nonempty library name");
    for (ast_node_t *p = node; ast_is_pair(p); p = ast_cdr(p)) {
        ast_node_t *part = ast_car(p);
        if (part->type == AST_NUMBER_TEXT) {
            scm_val n = scm_datum_value(part);
            if (scm_is_bigint(n) && scm_positivep(n) == SCM_TRUE) continue;
        }
        if (!ast_is_symbol(part) && !(part->type == AST_FIXNUM && part->value.fixnum >= 0))
            pscm_eval_error(part, "expected a symbol or nonnegative integer in library name");
    }
    return scm_datum_value(node);
}

static vm_library_t *find_library(pscm_vm *vm, scm_val name) {
    for (vm_library_t *lib = vm->libraries; lib; lib = lib->next)
        if (scm_equal(lib->name, name) == SCM_TRUE) return lib;
    return NULL;
}

static ast_node_t *declaration_name(ast_node_t *form) {
    if (!ast_is_pair(form) || !pscm_named(ast_car(form), "define-library") || !ast_is_pair(ast_cdr(form)))
        pscm_eval_error(form, "expected a define-library declaration");
    pscm_form_length(ast_cdr(form), form);
    return ast_car(ast_cdr(form));
}

static vm_library_t *register_library(pscm_vm *vm, form_t *form, scm_val name) {
    vm_library_t *lib = scm_session_object(sizeof(*lib), trace_library, dispose_library);
    lib->vm = vm;
    lib->name = name;
    lib->form = form;
    form->owners++;
    lib->next = vm->libraries;
    vm->libraries = lib;
    return lib;
}

void pscm_define_library(pscm_vm *vm, form_t *form) {
    scm_val name = library_name(declaration_name(form->node));
    if (find_library(vm, name)) pscm_eval_error(form->node, "duplicate library declaration");
    register_library(vm, form, name);
}

typedef struct {
    size_t index;
    const pscm_compiled_key *next;
} syntax_keys_t;

static void restore_key(void *context, ast_node_t *id) {
    syntax_keys_t *keys = context;
    if (keys->next->key && keys->index == keys->next->index) {
        id->value.symbol.key = keys->next->key;
        keys->next++;
    }
    keys->index++;
}

static void restore_library_syntax(ast_node_t *decls, const pscm_compiled_syntax *syntax) {
    if (!syntax || !syntax->name) return;
    for (; ast_is_pair(decls); decls = ast_cdr(decls)) {
        ast_node_t *decl = ast_car(decls);
        if (!pscm_named(ast_car(decl), "begin")) continue;
        for (ast_node_t *p = ast_cdr(decl); ast_is_pair(p); p = ast_cdr(p)) {
            ast_node_t *args = ast_cdr(ast_car(p));
            if (!syntax->name) scm_runtime_error("invalid compiled macro inventory");
            ast_car(args)->value.symbol.key = syntax->name;
            syntax_keys_t keys = {0, syntax->keys};
            syntax_identifiers(ast_car(ast_cdr(args)), restore_key, &keys);
            if (keys.next->key) scm_runtime_error("invalid compiled macro key index");
            syntax++;
        }
    }
    if (syntax->name) scm_runtime_error("missing compiled macro");
}

void pscm_register_compiled_library(pscm_vm *vm, const pscm_compiled_library *spec) {
    form_t *form = pscm_own_form(vm, NULL, spec->filename);
    if (!form) scm_runtime_error("out of memory");
    parser_t parser;
    parser_init(&parser, spec->declaration, form->filename);
    form->node = parser_parse(&parser);
    if (parser.had_error || !form->node) {
        pscm_release_form(vm, form);
        scm_runtime_error("invalid compiled library: %s", parser.error_message);
    }
    scm_val name = library_name(declaration_name(form->node));
    vm_library_t *lib = register_library(vm, form, name);
    lib->compiled = spec->slots;
    restore_library_syntax(ast_cdr(ast_cdr(form->node)), spec->syntax);
    pscm_release_form(vm, form);
}

static vm_library_t *resolve_library(pscm_vm *vm, ast_node_t *node) {
    scm_val name = library_name(node);
    vm_library_t *lib = find_library(vm, name);
    if (lib) return lib;
    const char *filename = NULL, *source = NULL;
    if (!vm->resolver || !vm->resolver(vm->resolver_context, vm->current_form->filename, name, &filename, &source))
        pscm_eval_error(node, "library is unavailable in the embedded evaluator");
    if (!filename || !source) pscm_eval_error(node, "resolver must supply a filename and source");
    size_t size = 0;
    while (size <= SOURCE_LIMIT && source[size]) size++;
    if (size > SOURCE_LIMIT) pscm_eval_error(node, "resolved library source exceeds 64 KiB");

    // Give the parsed form an owner before any validation that can unwind to C.
    lib = scm_session_object(sizeof(*lib), trace_library, dispose_library);
    lib->vm = vm;
    lib->form = pscm_own_form(vm, NULL, filename);
    if (!lib->form) scm_runtime_error("out of memory");
    parser_t parser;
    parser_init(&parser, source, lib->form->filename);
    lib->form->node = parser_parse(&parser);
    if (parser.had_error) scm_runtime_error("%s", parser.error_message);
    if (!lib->form->node) scm_runtime_error("%s: expected a library declaration", filename);
    ast_node_t *extra = parser_parse(&parser);
    if (extra) {
        ast_free(extra);
        scm_runtime_error("%s: expected exactly one library declaration", filename);
    }
    if (parser.had_error) scm_runtime_error("%s", parser.error_message);
    lib->name = library_name(declaration_name(lib->form->node));
    if (scm_equal(lib->name, name) == SCM_FALSE) scm_runtime_error("%s: resolved library name differs from import", filename);
    lib->next = vm->libraries;
    vm->libraries = lib;
    return lib;
}

static void alias(environment_t *dest, const char *name, binding_t *binding) {
    if (binding->origin) binding = binding->origin;
    for (binding_t *b = dest->bindings; b; b = b->next) {
        if (strcmp(b->name, name)) continue;
        if (b != binding && b->origin != binding) scm_runtime_error("conflicting binding: %s", name);
        return;
    }
    pscm_define(dest, name, SCM_VOID)->origin = binding;
}

static const char *identifier(ast_node_t *node) {
    if (!ast_is_symbol(node)) pscm_eval_error(node, "expected an identifier");
    return identifier_key(node);
}

static void export_bindings(environment_t *exports, environment_t *scope, ast_node_t *specs) {
    for (; ast_is_pair(specs); specs = ast_cdr(specs)) {
        ast_node_t *spec = ast_car(specs);
        const char *internal, *external;
        if (ast_is_pair(spec) && pscm_named(ast_car(spec), "rename") && pscm_form_length(spec, spec) == 3) {
            internal = identifier(ast_car(ast_cdr(spec)));
            external = identifier(ast_car(ast_cdr(ast_cdr(spec))));
        } else internal = external = identifier(spec);
        binding_t *binding = pscm_find_binding(scope, internal);
        if (!binding) pscm_eval_error(spec, "library exports an unbound identifier");
        alias(exports, external, binding);
    }
}

static void release_declaration(void *data) {
    declaration_t *d = data;
    if (d->source) pscm_release_form(d->vm, d->source);
}

static declaration_t *declaration(pscm_vm *vm, form_t *source, ast_node_t *node) {
    declaration_t *d = scm_session_object(sizeof(*d), NULL, release_declaration);
    d->vm = vm;
    d->source = source;
    source->owners++;
    d->node = node;
    return d;
}

static declaration_t **flatten(pscm_vm *vm, declaration_t **tail, ast_node_t *decl, unsigned depth) {
    if (depth >= 32) pscm_eval_error(decl, "library declaration nesting limit exceeded");
    if (!pscm_form_length(decl, decl)) pscm_eval_error(decl, "expected a library declaration");
    ast_node_t *head = ast_car(decl);
    if (pscm_named(head, "cond-expand")) {
        const char *error;
        ast_node_t *body = select_features(ast_cdr(decl), pscm_vm_library_available, vm, &error);
        if (error) pscm_eval_error(decl, error);
        for (; body && ast_is_pair(body); body = ast_cdr(body))
            tail = flatten(vm, tail, ast_car(body), depth + 1);
    } else if (pscm_named(head, "include-library-declarations")) {
        form_t *caller = vm->current_form;
        ast_node_t *files = ast_cdr(decl);
        if (!ast_is_pair(files)) pscm_eval_error(decl, "expected a declaration filename");
        for (; ast_is_pair(files); files = ast_cdr(files)) {
            ast_node_t *path = ast_car(files);
            const char *filename = NULL, *source = NULL;
            if (path->type != AST_STRING || memchr(path->value.string.data, 0, path->value.string.length))
                pscm_eval_error(path, "expected include path string");
            if (!vm->include_resolver || !vm->include_resolver(vm->include_context, caller->filename,
                    path->value.string.data, &filename, &source) || !source || !filename)
                pscm_eval_error(path, "cannot resolve library declarations");
            size_t size = 0;
            while (size <= SOURCE_LIMIT && source[size]) size++;
            if (size > SOURCE_LIMIT) pscm_eval_error(path, "included declarations exceed 64 KiB");
            parser_t parser;
            parser_init(&parser, source, filename);
            declaration_t *included = NULL, **next = &included;
            for (;;) {
                // Reserve the owner before parsing so errors and retries release all input.
                declaration_t *d = scm_session_object(sizeof(*d), NULL, release_declaration);
                d->vm = vm;
                d->source = pscm_own_form(vm, NULL, filename);
                if (!d->source) scm_runtime_error("out of memory");
                parser.filename = d->source->filename;
                d->source->node = parser_parse(&parser);
                if (parser.had_error) scm_runtime_error("%s", parser.error_message);
                if (!d->source->node) { scm_session_free(d); break; }
                d->node = d->source->node;
                *next = d;
                next = &d->next;
            }
            while (included) {
                declaration_t *d = included;
                included = d->next;
                vm->current_form = d->source;
                tail = flatten(vm, tail, d->node, depth + 1);
                vm->current_form = caller;
                scm_session_free(d);
            }
        }
    } else {
        *tail = declaration(vm, vm->current_form, decl);
        tail = &(*tail)->next;
    }
    return tail;
}

static scm_val initialize_library(void *data, size_t argc, const scm_val *argv) {
    (void)argc; (void)argv;
    vm_library_t *lib = data;
    pscm_vm *vm = lib->vm;
    vm->current_form = lib->form;
    environment_t *scope = pscm_make_environment(NULL), *exports = pscm_make_environment(NULL);
    declaration_t *decls = NULL, **tail = &decls;
    for (ast_node_t *p = ast_cdr(ast_cdr(lib->form->node)); ast_is_pair(p); p = ast_cdr(p))
        tail = flatten(vm, tail, ast_car(p), 0);
    for (declaration_t *d = decls; d; d = d->next) {
        vm->current_form = d->source;
        ast_node_t *head = ast_car(d->node);
        if (pscm_named(head, "import")) pscm_import_libraries(vm, scope, d->node);
        else if (!pscm_named(head, "begin") && !pscm_named(head, "export") && !pscm_named(head, "include") && !pscm_named(head, "include-ci"))
            pscm_eval_error(d->node, "unsupported library declaration");
    }
    for (const pscm_compiled_slot *s = lib->compiled; s && s->name; s++)
        pscm_define(scope, s->name, SCM_VOID)->compiled_slot = s->value;
    if (vm->compile_library) vm->compile_library(vm->compiler_context, lib->form, lib->name, scope, decls);
    else for (declaration_t *d = decls; d; d = d->next) {
        vm->current_form = d->source;
        ast_node_t *head = ast_car(d->node);
        if (pscm_named(head, "begin")) pscm_sequence(vm, scope, ast_cdr(d->node));
        if (pscm_named(head, "include") || pscm_named(head, "include-ci"))
            pscm_evaluate_include(vm, scope, d->node, pscm_named(head, "include-ci"));
    }
    while (decls) {
        declaration_t *d = decls;
        decls = d->next;
        vm->current_form = d->source;
        if (pscm_named(ast_car(d->node), "export")) export_bindings(exports, scope, ast_cdr(d->node));
        vm->current_form = lib->form;
        scm_session_free(d);
    }
    lib->exports = exports;
    return SCM_VOID;
}

static environment_t *library_exports(pscm_vm *vm, ast_node_t *node) {
    vm_library_t *lib = resolve_library(vm, node);
    if (lib->exports) return lib->exports;
    if (lib->initializing) pscm_eval_error(node, "cyclic library import");
    if (++vm->import_depth > 32) pscm_eval_error(node, "library import depth exceeded");
    pscm_error error;
    lib->initializing = 1;
    int ok = pscm_with_vm(vm, initialize_library, lib, 0, NULL, NULL, &error);
    lib->initializing = 0;
    vm->import_depth--;
    if (!ok) {
        if (error.has_condition) scm_unhandled_condition(error.condition, error.message);
        scm_runtime_error("%s: %s", lib->form->filename, error.message);
    }
    return lib->exports;
}

static const struct {
    const char *name, *exports;
} libraries[] = {
#include "exports.inc"
};

static const char *builtin_exports(ast_node_t *name) {
    if (pscm_form_length(name, name) != 2 || !pscm_named(ast_car(name), "scheme"))
        return NULL;
    ast_node_t *id = ast_car(ast_cdr(name));
    for (size_t i = 0; i < sizeof(libraries) / sizeof(*libraries); i++)
        if (pscm_named(id, libraries[i].name))
            return libraries[i].exports;
    return NULL;
}

static int import_builtin(pscm_vm *vm, environment_t *dest, ast_node_t *name) {
    const char *names = builtin_exports(name);
    if (!names)
        return 0;
    while (*names) {
        size_t n = strcspn(names, " ");
        char id[64];
        if (n >= sizeof(id))
            scm_runtime_error("invalid builtin export");
        memcpy(id, names, n);
        id[n] = 0;
        binding_t *b = pscm_find_binding(vm->builtins, id);
        if (!b)
            scm_runtime_error("missing library implementation: %s", id);
        alias(dest, id, b);
        names += n + 1;
    }
    return 1;
}

int pscm_vm_library_available(void *context, ast_node_t *name) {
    pscm_vm *vm = context;
    scm_val key = library_name(name);
    if (builtin_exports(name)) return 1;
    if (find_library(vm, key)) return 1;
    const char *filename = NULL, *source = NULL;
    return vm->resolver && vm->resolver(vm->resolver_context, vm->current_form->filename, key,
                                        &filename, &source) && filename && source;
}

static void import_set(pscm_vm *vm, environment_t *dest, ast_node_t *spec) {
    if (!pscm_form_length(spec, spec)) pscm_eval_error(spec, "expected an import set");
    ast_node_t *head = ast_car(spec), *args = ast_cdr(spec);
    int only = pscm_named(head, "only"), except = pscm_named(head, "except");
    int rename = pscm_named(head, "rename"), prefix = pscm_named(head, "prefix");
    if (!only && !except && !rename && !prefix) {
        if (import_builtin(vm, dest, spec)) return;
        environment_t *exports = library_exports(vm, spec);
        for (binding_t *b = exports->bindings; b; b = b->next) alias(dest, b->name, b);
        return;
    }
    if (!ast_is_pair(args)) pscm_eval_error(spec, "expected an import set after modifier");
    environment_t *inner = pscm_make_environment(NULL);
    import_set(vm, inner, ast_car(args));
    args = ast_cdr(args);
    if (prefix) {
        if (pscm_form_length(args, spec) != 1) pscm_eval_error(spec, "prefix expects one identifier");
        const char *pre = identifier(ast_car(args));
        size_t length = strlen(pre);
        for (binding_t *b = inner->bindings; b; b = b->next) {
            char *name = scm_session_alloc(length + strlen(b->name) + 1);
            memcpy(name, pre, length);
            memcpy(name + length, b->name, strlen(b->name) + 1);
            alias(dest, name, b);
            scm_session_free(name);
        }
    } else {
        for (ast_node_t *p = args; ast_is_pair(p); p = ast_cdr(p)) {
            ast_node_t *item = ast_car(p);
            if (rename && pscm_form_length(item, item) != 2) pscm_eval_error(item, "rename expects identifier pairs");
            const char *from = identifier(rename ? ast_car(item) : item);
            if (!pscm_find_binding(inner, from)) pscm_eval_error(item, "import names an unavailable export");
        }
        for (binding_t *b = inner->bindings; b; b = b->next) {
            const char *name = b->name;
            int matched = 0;
            for (ast_node_t *p = args; ast_is_pair(p); p = ast_cdr(p)) {
                ast_node_t *item = ast_car(p);
                if (strcmp(identifier(rename ? ast_car(item) : item), b->name)) continue;
                if (matched) pscm_eval_error(item, "duplicate import modifier");
                matched = 1;
                if (rename) name = identifier(ast_car(ast_cdr(item)));
            }
            if ((only && !matched) || (except && matched)) continue;
            alias(dest, name, b);
        }
    }
    pscm_release_environment(inner);
}

typedef struct {
    scm_header_t header;
    pscm_vm *vm;
    environment_t *env;
} environment_value_t;

static void trace_specifier(scm_marker_t *marker, void *data) {
    scm_mark_pointer(marker, ((environment_value_t *)data)->env);
}

environment_t *pscm_environment_scope(pscm_vm *vm, scm_val spec) {
    if (!scm_is_ptr(spec) || scm_ptr_type(spec) != SCM_TYPE_ENVIRONMENT)
        scm_runtime_error("expected an environment specifier");
    environment_value_t *value = scm_to_ptr(spec);
    if (value->vm != vm)
        scm_runtime_error("environment belongs to another VM");
    return value->env;
}

// Serialize a single Scheme datum with labels and escaped identifiers, then use
// the same parser as the source API. The new form owns its diagnostic filename.
form_t *pscm_datum_form(pscm_vm *vm, scm_val datum, const char *filename, int shared) {
    scm_string_t *s = scm_to_ptr(scm_datum_text(datum, shared));
    if (s->length > SOURCE_LIMIT)
        scm_runtime_error("eval datum exceeds source limit");
    form_t *form = pscm_own_form(vm, NULL, filename);
    if (!form)
        scm_runtime_error("out of memory");
    parser_t parser;
    parser_init(&parser, s->data, form->filename);
    parser.from_eval_datum = shared;
    form->node = parser_parse(&parser);
    if (!form->node || parser.had_error || parser.current.type != TOK_EOF) {
        pscm_release_form(vm, form);
        scm_runtime_error("invalid evaluation datum");
    }
    return form;
}

static scm_val wrap_environment(pscm_vm *vm, environment_t *env) {
    environment_value_t *obj = scm_session_object(sizeof(*obj), trace_specifier, NULL);
    *obj = (environment_value_t){{.type = SCM_TYPE_ENVIRONMENT, .size = sizeof(*obj)}, vm, env};
    return scm_from_ptr(obj);
}

static scm_val make_environment_spec(void *data, size_t argc, const scm_val *argv) {
    pscm_vm *vm = data;
    environment_t *env = pscm_make_environment(NULL);
    form_t *caller = vm->current_form;
    const char *filename = caller ? caller->filename : "<environment>";
    for (size_t i = 0; i < argc; i++) {
        declaration_t *owner = scm_session_object(sizeof(*owner), NULL, release_declaration);
        owner->vm = vm;
        owner->source = pscm_datum_form(vm, argv[i], filename, 0);
        vm->current_form = owner->source;
        import_set(vm, env, owner->source->node);
        vm->current_form = caller;
        scm_session_free(owner);
    }
    env->immutable = 1;
    return wrap_environment(vm, env);
}

static scm_val interaction_spec(void *data, size_t argc, const scm_val *argv) {
    (void)argv;
    if (argc)
        scm_runtime_error("interaction-environment: expected no arguments");
    pscm_vm *vm = data;
    return wrap_environment(vm, vm->global);
}

static scm_val report_spec(void *data, size_t argc, const scm_val *argv) {
    if (argc != 1 || argv[0] != scm_from_fixnum(5))
        scm_runtime_error("expected report version 5");
    scm_val lib = scm_cons(scm_intern("scheme", 6), scm_cons(scm_intern("r5rs", 4), SCM_NIL));
    return make_environment_spec(data, 1, &lib);
}
static scm_val null_spec(void *data, size_t argc, const scm_val *argv) {
    scm_val spec = report_spec(data, argc, argv);
    binding_t **slot = &pscm_environment_scope(data, spec)->bindings;
    while (*slot) {
        binding_t *b = *slot;
        if (b->origin->syntax || b->origin->transformer)
            slot = &b->next;
        else {
            *slot = b->next;
            scm_session_free(b);
        }
    }
    return spec;
}

void pscm_install_environments(pscm_vm *vm) {
    pscm_define(vm->global, "environment", scm_make_array_proc(make_environment_spec, vm));
    pscm_define(vm->global, "interaction-environment", scm_make_array_proc(interaction_spec, vm));
    pscm_define(vm->global, "scheme-report-environment", scm_make_array_proc(report_spec, vm));
    pscm_define(vm->global, "null-environment", scm_make_array_proc(null_spec, vm));
}

void pscm_import_libraries(pscm_vm *vm, environment_t *env, ast_node_t *form) {
    if (env->immutable) scm_runtime_error("cannot import into an immutable environment");
    ast_node_t *sets = ast_cdr(form);
    pscm_form_length(sets, form);
    environment_t *imports = pscm_make_environment(NULL);
    for (; ast_is_pair(sets); sets = ast_cdr(sets)) import_set(vm, imports, ast_car(sets));
    // Validate the entire declaration before publishing any aliases.
    for (binding_t *b = imports->bindings; b; b = b->next) {
        for (binding_t *old = env->bindings; old; old = old->next)
            if (!strcmp(old->name, b->name) && old->origin != b->origin)
                scm_runtime_error("conflicting import: %s", b->name);
    }
    while (imports->bindings) {
        binding_t *b = imports->bindings;
        imports->bindings = b->next;
        binding_t *existing = pscm_find_binding(env, b->name);
        if (existing && (existing == b->origin || existing->origin == b->origin)) scm_session_free(b);
        else {
            b->next = env->bindings;
            env->bindings = b;
        }
    }
    pscm_release_environment(imports);
}
