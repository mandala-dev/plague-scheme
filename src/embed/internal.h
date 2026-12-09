#ifndef PSCM_EMBED_INTERNAL_H
#define PSCM_EMBED_INTERNAL_H

#include "eval.h"
#include "compiled.h"
#include "compiler/read.h"
#include "compiler/syntax.h"
#include "runtime/session.h"
#include "runtime/prims.h"

enum { STEP_LIMIT = 10000, DEPTH_LIMIT = 128, ARGUMENT_LIMIT = SCM_APPLY_MAX_ARGS, SOURCE_LIMIT = 65536 };

typedef struct binding {
    scm_val value;
    scm_val *compiled_slot;
    struct binding *origin;
    const char *introduced_from; /* original key within name, for a template alias */
    const char *syntax;
    struct transformer *transformer;
    int writable_alias, uninitialized, builtin;
    struct binding *next, *bucket_next;
    char name[];
} binding_t;

typedef struct environment {
    binding_t *bindings;
    binding_t **buckets;
    struct environment *parent, *definition_site;
    int captured, immutable;
} environment_t;

typedef struct form {
    ast_node_t *node;
    struct form *next;
    size_t owners;
    struct form *use_form, *definition_form;
    syntax_storage_t expansion;
    char filename[];
} form_t;

typedef struct vm_boundary {
    scm_control_t control;
    struct vm_boundary *previous;
} vm_boundary_t;

typedef struct {
    scm_val proc;
    size_t argc;
    const scm_val *argv;
} vm_call_roots_t;

typedef struct declaration {
    struct declaration *next;
    ast_node_t *node;
    pscm_vm *vm;
    form_t *source;
} declaration_t;

struct pscm_vm {
    size_t gc_interval, gc_next;
    vm_boundary_t *boundaries;
    const vm_call_roots_t *gc_entry;
    scm_val *const *compiled_roots;
    scm_runtime_session_t runtime;
    form_t *current_form;
    size_t source_forms, builtin_forms;
    scm_val port_parameters[3];
    environment_t *global, *builtins;
    struct vm_library *libraries;
    pscm_library_resolver resolver;
    void *resolver_context;
    pscm_include_resolver include_resolver;
    void *include_context;
    unsigned import_depth;
    void (*compile_library)(void *context, form_t *source, scm_val name, environment_t *scope, declaration_t *declarations);
    void *compiler_context;
    uint64_t expansion_id;
    pscm_handle *handles;
    unsigned steps;
    int interrupted;
    unsigned budget;
    unsigned entries;
    pscm_status exit_status;
    scm_val exit_value;
    scm_val command_line_reversed;
    scm_val environment_reversed;
    int (*interrupt)(void *);
    void *interrupt_context;
    struct dynamic_extent *extent;
    uint64_t machine_barrier, next_barrier;
    unsigned machines;
};

environment_t *pscm_make_environment(environment_t *parent);
binding_t *pscm_find_binding(environment_t *env, const char *name);
void pscm_link_binding(environment_t *env, binding_t *binding);
binding_t *pscm_define(environment_t *env, const char *name, scm_val value);
environment_t *pscm_definition_scope(environment_t *env, const char *name);
void pscm_reserve_definition(environment_t *env, ast_node_t *name, ast_node_t *source);
void pscm_publish_definitions(environment_t *env, environment_t *prepared);
void pscm_release_environment(environment_t *env);
void pscm_release_form(pscm_vm *vm, form_t *form);
form_t *pscm_own_form(pscm_vm *vm, ast_node_t *node, const char *filename);
void pscm_eval_error(ast_node_t *node, const char *message);
size_t pscm_form_length(ast_node_t *items, ast_node_t *source);
int pscm_named(ast_node_t *node, const char *name);
scm_val pscm_sequence(pscm_vm *vm, environment_t *env, ast_node_t *forms);
scm_val pscm_evaluate_forms(pscm_vm *vm, environment_t *env, form_t *forms);
scm_val pscm_managed_procedure(scm_array_proc_t function, void *data);
environment_t *pscm_environment_scope(pscm_vm *vm, scm_val spec);
form_t *pscm_datum_form(pscm_vm *vm, scm_val datum, const char *filename, int shared);
void pscm_install_environments(pscm_vm *vm);
form_t *pscm_load_forms(pscm_vm *vm, scm_val path);
form_t *pscm_include_forms(pscm_vm *vm, ast_node_t *path, int fold_case);
void pscm_define_record(environment_t *env,ast_node_t *args);
void pscm_trace_roots(scm_marker_t *marker, void *data);
void pscm_schedule_gc(pscm_vm *vm);
int pscm_is_machine_procedure(scm_val procedure);
scm_val pscm_compiled_entry(pscm_vm *vm);
scm_val pscm_parameterize_procedure(pscm_vm *vm);
void pscm_install_control(pscm_vm *vm);
void pscm_refresh_template_bindings(environment_t *expansion);
void pscm_install_transformer(pscm_vm *vm, environment_t *dest, environment_t *definition,
                         ast_node_t *name, ast_node_t *transformer);
ast_node_t *pscm_expand_transformer(pscm_vm *vm, environment_t *env, struct transformer *macro,
                                     ast_node_t *use, form_t **owner, environment_t **expanded_env);
int pscm_vm_library_available(void *vm, ast_node_t *name);
scm_val pscm_evaluate_include(pscm_vm *vm, environment_t *env, ast_node_t *form, int fold_case);
void pscm_register_compiled_library(pscm_vm *vm, const pscm_compiled_library *spec);
void pscm_define_library(pscm_vm *vm, form_t *form);
void pscm_import_libraries(pscm_vm *vm, environment_t *env, ast_node_t *form);
#endif
