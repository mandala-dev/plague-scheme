#include "internal.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

typedef struct transformer {
    pscm_vm *vm;
    environment_t *scope;
    form_t *form;
    ast_node_t *rules;
} transformer_t;

static void trace_transformer(scm_marker_t *marker, void *data) {
    scm_mark_pointer(marker, ((transformer_t *)data)->scope);
}

static void dispose_transformer(void *data) {
    transformer_t *t = data;
    pscm_release_form(t->vm, t->form);
}

void pscm_install_transformer(pscm_vm *vm, environment_t *dest, environment_t *definition,
                         ast_node_t *name, ast_node_t *rules) {
    if (!ast_is_symbol(name)) pscm_eval_error(name, "expected macro name");
    if (!ast_is_pair(rules) || !ast_is_symbol(ast_car(rules))) pscm_eval_error(rules, "expected syntax-rules");
    binding_t *keyword = pscm_find_binding(definition, identifier_key(ast_car(rules)));
    if (keyword && keyword->origin) keyword = keyword->origin;
    if (!keyword || !keyword->syntax || strcmp(keyword->syntax, "syntax-rules"))
        pscm_eval_error(rules, "expected syntax-rules");
    const char *error = syntax_validate(rules);
    if (error) pscm_eval_error(rules, error);
    transformer_t *t = scm_session_object(sizeof(*t), trace_transformer, dispose_transformer);
    *t = (transformer_t){vm, definition, vm->current_form, rules};
    t->form->owners++;
    for (environment_t *scope = definition; scope && !scope->captured; scope = scope->parent) scope->captured = 1;
    pscm_define(dest, identifier_key(name), SCM_VOID)->transformer = t;
}

typedef struct {
    transformer_t *macro;
    environment_t *scope;
    ast_node_t *use;
    form_t *output;
    uint64_t id;
    ast_node_t *expanded;
} invocation_t;

static binding_t *literal_binding(environment_t *env, ast_node_t *id) {
    binding_t *b = pscm_find_binding(env, identifier_key(id));
    if (b && b->origin) b = b->origin;
    // An introduced, unbound identifier has a hygiene key but no location.
    return b && b->introduced_from && !b->origin ? NULL : b;
}

static int same_identifier(void *data, ast_node_t *pattern, ast_node_t *input) {
    invocation_t *call = data;
    binding_t *a = literal_binding(call->macro->scope, pattern);
    binding_t *b = literal_binding(call->scope->parent, input);
    return a || b ? a == b : pattern->value.symbol.length == input->value.symbol.length &&
                             !memcmp(symbol_name(pattern), symbol_name(input), input->value.symbol.length);
}

static void resolve_template_binding(environment_t *expansion, binding_t *entry) {
    binding_t *visible = pscm_find_binding(expansion->definition_site, entry->introduced_from);
    entry->origin = visible && visible->origin ? visible->origin : visible;
    entry->writable_alias = visible && (!visible->origin || visible->writable_alias);
    entry->syntax = visible ? NULL : "<unbound macro identifier>";
}

void pscm_refresh_template_bindings(environment_t *expansion) {
    for (binding_t *b = expansion->bindings; b; b = b->next)
        if (b->introduced_from) resolve_template_binding(expansion, b);
}

static const char *introduce(void *data, ast_node_t *symbol) {
    invocation_t *call = data;
    const char *original = identifier_key(symbol);
    size_t size = strlen(original) + 32;
    char *key = scm_session_alloc(size);
    // The first byte cannot occur in a source identifier.
    snprintf(key, size, "\xff%" PRIu64 ":%s", call->id, original);
    binding_t *entry = pscm_find_binding(call->scope, key);
    if (!entry) {
        entry = pscm_define(call->scope, key, SCM_VOID);
        entry->introduced_from = strchr(entry->name, ':') + 1;
        resolve_template_binding(call->scope, entry);
    }
    scm_session_free(key);
    return entry->name;
}

static int auxiliary(void *data, ast_node_t *id, const char *name) {
    invocation_t *call = data;
    binding_t *b = literal_binding(call->macro->scope, id);
    return b && b->syntax && !strcmp(b->syntax, name);
}

static int number_equal(ast_node_t *a, ast_node_t *b) {
    return scm_eqv(scm_datum_value(a), scm_datum_value(b)) == SCM_TRUE;
}

static scm_val expand(void *data, size_t argc, const scm_val *argv) {
    (void)argc; (void)argv;
    invocation_t *call = data;
    const char *error = NULL;
    syntax_context_t context = {call, introduce, same_identifier, auxiliary, number_equal};
    ast_node_t *expanded = syntax_apply(&call->output->expansion, context, call->macro->rules, call->use, &error);
    if (error) pscm_eval_error(call->use, error);
    call->expanded = expanded;
    return SCM_VOID;
}

ast_node_t *pscm_expand_transformer(pscm_vm *vm, environment_t *env, transformer_t *macro,
                                     ast_node_t *use, form_t **owner, environment_t **expanded_env) {
    environment_t *scope = pscm_make_environment(env);
    scope->definition_site = macro->scope;
    form_t *form = pscm_own_form(vm, NULL, vm->current_form->filename);
    if (!form) scm_runtime_error("out of memory");
    form->use_form = vm->current_form;
    form->definition_form = macro->form;
    form->use_form->owners++;
    form->definition_form->owners++;
    invocation_t call = {macro, scope, use, form, ++vm->expansion_id, NULL};
    pscm_error error;
    if (!pscm_with_vm(vm, expand, &call, 0, NULL, NULL, &error)) {
        pscm_release_form(vm, form);
        pscm_release_environment(scope);
        if (error.has_condition) scm_unhandled_condition(error.condition, error.message);
        scm_runtime_error("%s", error.message);
    }
    *owner = form;
    *expanded_env = scope;
    return call.expanded;
}
