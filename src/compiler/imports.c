#include "expansion_nodes.h"
#include "embed/files.h"
#include "embed/internal.h"
#include "memory.h"
#include <stdlib.h>
#include <string.h>

/* The evaluator resolves declarations, export identities and import modifiers.
   Library bodies are expanded into the generated program at their first import. */
typedef struct location {
    struct location *next;
    binding_t *binding;
    macro_env_t *scope;
} location_t;

typedef struct source_owner {
    struct source_owner *next;
    form_t *form;
    int borrowed;
} source_owner_t;

struct compiler_modules {
    macro_env_t *root;
    pscm_vm *vm;
    const char *filename;
    char **paths;
    size_t path_count;
    file_resolver_t files;
    source_owner_t *sources;
    location_t *locations;
    module_image_t *images;
    ast_node_t **forms, **program;
    size_t count, used, capacity;
    char *error;
};

compiler_modules_t *compiler_modules_create(macro_env_t *root, const char *filename,
                                           char **paths, size_t path_count) {
    compiler_modules_t *m = compiler_zalloc(sizeof(*m));
    m->root = root;
    m->filename = filename;
    m->paths = paths;
    m->path_count = path_count;
    return m;
}

static void keep_source(compiler_modules_t *m, form_t *form, int borrowed) {
    source_owner_t *owner = compiler_zalloc(sizeof(*owner));
    *owner = (source_owner_t){m->sources, form, borrowed};
    m->sources = owner;
    if (!borrowed) form->owners++;
}

const module_image_t *compiler_module_images(const compiler_modules_t *m) {
    return m->images;
}

void compiler_modules_destroy(compiler_modules_t *m) {
    while (m->sources) {
        source_owner_t *owner = m->sources;
        m->sources = owner->next;
        if (owner->borrowed) owner->form->node = NULL;
        pscm_release_form(m->vm, owner->form);
        free(owner);
    }
    while (m->locations) {
        location_t *loc = m->locations;
        m->locations = loc->next;
        free(loc);
    }
    while (m->images) {
        module_image_t *module = m->images;
        m->images = module->next;
        while (module->slots) {
            module_slot_t *slot = module->slots;
            module->slots = slot->next;
            free(slot);
        }
        while (module->syntax) {
            module_syntax_t *syntax = module->syntax;
            module->syntax = syntax->next;
            while (syntax->keys) {
                module_key_t *key = syntax->keys;
                syntax->keys = key->next;
                free(key);
            }
            free(syntax);
        }
        free(module->filename);
        free(module->declaration);
        free(module);
    }
    pscm_vm_destroy(m->vm);
    free(m->files.filename);
    free(m->program);
    free(m->error);
    free(m);
}

static int resolve_library(void *context, const char *from, scm_val name,
                           const char **filename, const char **source) {
    compiler_modules_t *m = context;
    if (pscm_load_library_file(&m->files, from, name, filename, source)) return 1;
    for (size_t i = 0; i < m->path_count + 2; i++) {
        const char *dir = i < m->path_count ? m->paths[i] : i == m->path_count ? "." : "lib";
        size_t length = strlen(dir);
        char *base = compiler_zalloc(length + 2);
        memcpy(base, dir, length);
        base[length] = '/';
        int found = pscm_load_library_file(&m->files, base, name, filename, source);
        free(base);
        if (found) return 1;
    }
    return 0;
}

static void import_names(compiler_modules_t *m, macro_env_t *dest, environment_t *scope) {
    for (binding_t *b = scope->bindings; b; b = b->next) {
        binding_t *origin = b->origin;
        location_t *loc = m->locations;
        while (loc && loc->binding != origin) loc = loc->next;
        if (loc) macro_alias(dest, b->name, loc->scope, origin->name);
        else macro_import_binding(dest, b->name, origin->name);
    }
}

static void append_body(compiler_modules_t *m, macro_env_t *scope, ast_node_t **forms, size_t count) {
    size_t n = 0;
    ast_node_t **body = macro_expand_toplevel(scope, forms, count, &n, &m->error);
    if (!body) return;
    if (m->used + n > m->capacity) {
        m->capacity = 2 * (m->used + n);
        ast_node_t **buffer = compiler_zalloc(m->capacity * sizeof(*buffer));
        if (m->used) memcpy(buffer, m->program, m->used * sizeof(*buffer));
        free(m->program);
        m->program = buffer;
    }
    if (n) memcpy(m->program + m->used, body, n * sizeof(*body));
    m->used += n;
    free(body);
}

typedef struct {
    compiler_modules_t *modules;
    macro_env_t *macros;
    environment_t *scope;
    module_image_t *image;
    scm_val syntax;
} publishing_t;

typedef struct {
    size_t index;
    module_key_t **tail;
} syntax_keys_t;

static void save_key(void *context, ast_node_t *id) {
    syntax_keys_t *keys = context;
    if (id->value.symbol.key) {
        module_key_t *entry = compiler_zalloc(sizeof(*entry));
        entry->index = keys->index;
        entry->key = identifier_key(id);
        *keys->tail = entry;
        keys->tail = &entry->next;
    }
    keys->index++;
}

static void publish_name(void *context, const char *name, ast_node_t *variable, ast_node_t *rules) {
    publishing_t *p = context;
    binding_t *binding = pscm_define(p->scope, name, SCM_VOID);
    location_t *loc = compiler_zalloc(sizeof(*loc));
    *loc = (location_t){p->modules->locations, binding, p->macros};
    p->modules->locations = loc;
    if (variable) {
        module_slot_t *slot = compiler_zalloc(sizeof(*slot));
        *slot = (module_slot_t){p->image->slots, name, identifier_key(variable)};
        p->image->slots = slot;
    } else if (rules) {
        module_syntax_t *syntax = compiler_zalloc(sizeof(*syntax));
        syntax->name = name;
        syntax->next = p->image->syntax;
        p->image->syntax = syntax;
        syntax_keys_t keys = {0, &syntax->keys};
        syntax_identifiers(rules, save_key, &keys);
        // Generated names may contain a private byte outside UTF-8. Install
        // the compiled binding key once the runtime has parsed the rules.
        scm_val id = scm_make_symbol("compiled-transformer", 20);
        scm_val spec = scm_cons(id, scm_cons(scm_datum_value(rules), SCM_NIL));
        scm_val define = scm_cons(scm_make_symbol("define-syntax", 13), spec);
        p->syntax = scm_cons(define, p->syntax);
    }
}

static char *serialize(scm_val datum) {
    scm_val port = scm_open_output_string();
    scm_write_shared(2, datum, port);
    scm_string_t *text = scm_to_ptr(scm_get_output_string(port));
    return compiler_copy_string(text->data, text->length);
}

static void compile_library(void *context, form_t *source, scm_val name, environment_t *scope, declaration_t *declarations) {
    compiler_modules_t *m = context;
    macro_env_t *env = macro_library_scope(m->root, source->filename);
    import_names(m, env, scope);
    size_t count = 0;
    for (declaration_t *d = declarations; d; d = d->next)
        if (!pscm_named(ast_car(d->node), "import") && !pscm_named(ast_car(d->node), "export")) count++;
    ast_node_t **forms = compiler_zalloc((count + 1) * sizeof(*forms));
    size_t i = 0;
    for (declaration_t *d = declarations; d; d = d->next) {
        if (pscm_named(ast_car(d->node), "import") || pscm_named(ast_car(d->node), "export")) continue;
        keep_source(m, d->source, 0);
        ast_node_t *head = ast_car(d->node);
        forms[i++] = macro_pair(env, d->node, macro_keyword(env, head, symbol_name(head)), ast_cdr(d->node));
    }
    append_body(m, env, forms, count);
    free(forms);
    if (m->error) scm_runtime_error("%s", m->error);
    module_image_t *image = compiler_zalloc(sizeof(*image));
    image->next = m->images;
    image->filename = compiler_strdup(source->filename);
    image->source = source->node;
    m->images = image;
    publishing_t publishing = {m, env, scope, image, SCM_NIL};
    macro_defined_names(env, publish_name, &publishing);
    scm_val decls = SCM_NIL;
    for (declaration_t *d = declarations; d; d = d->next) {
        ast_node_t *head = ast_car(d->node);
        if (pscm_named(head, "import") || pscm_named(head, "export"))
            decls = scm_cons(scm_datum_value(d->node), decls);
    }
    scm_val syntax = scm_cons(scm_make_symbol("begin", 5), publishing.syntax);
    decls = scm_reverse(scm_cons(syntax, decls));
    scm_val library = scm_cons(scm_make_symbol("define-library", 14), scm_cons(name, decls));
    image->declaration = serialize(library);
}

static scm_val expand_program(void *context, size_t argc, const scm_val *argv) {
    (void)argc;
    (void)argv;
    compiler_modules_t *m = context;
    pscm_vm *vm = m->vm;
    form_t *caller = pscm_own_form(vm, NULL, m->filename);
    if (!caller) scm_runtime_error("out of memory");
    keep_source(m, caller, 1);
    vm->current_form = caller;
    for (size_t i = 0; i < m->count; i++) {
        if (!pscm_named(ast_car(m->forms[i]), "define-library")) continue;
        form_t *form = pscm_own_form(vm, m->forms[i], m->filename);
        if (!form) scm_runtime_error("out of memory");
        keep_source(m, form, 1);
        pscm_define_library(vm, form);
    }
    environment_t *scope = pscm_make_environment(NULL);
    for (size_t i = 0; i < m->count; i++) {
        ast_node_t *form = m->forms[i];
        if (pscm_named(ast_car(form), "import")) {
            macro_require_imports(m->root);
            pscm_import_libraries(vm, scope, form);
        }
    }
    /* An inline library may first be requested by Scheme's environment
       procedure after the generated executable has started. */
    for (size_t i = 0; i < m->count; i++) {
        ast_node_t *form = m->forms[i];
        if (!pscm_named(ast_car(form), "define-library")) continue;
        module_image_t *image = m->images;
        while (image && image->source != form) image = image->next;
        if (image) continue;
        image = compiler_zalloc(sizeof(*image));
        image->next = m->images;
        m->images = image;
        image->source = form;
        image->filename = compiler_strdup(m->filename);
        image->declaration = serialize(scm_datum_value(form));
    }
    import_names(m, m->root, scope);
    append_body(m, m->root, m->forms, m->count);
    return SCM_VOID;
}

ast_node_t **compiler_expand_program(compiler_modules_t *m, ast_node_t **forms, size_t count,
                                     size_t *expanded, char **error) {
    pscm_error diagnostic;
    m->vm = pscm_vm_create(NULL, &diagnostic);
    m->forms = forms;
    m->count = count;
    if (m->vm) {
        pscm_vm_set_include_resolver(m->vm, pscm_load_relative, &m->files);
        pscm_vm_set_library_resolver(m->vm, resolve_library, m);
        macro_set_library_query(m->root, pscm_vm_library_available, m->vm);
        m->vm->compile_library = compile_library;
        m->vm->compiler_context = m;
    }
    if (!m->vm || !pscm_with_vm(m->vm, expand_program, m, 0, NULL, NULL, &diagnostic) || m->error) {
        *error = compiler_strdup(m->error ? m->error : diagnostic.message);
        return NULL;
    }
    *expanded = m->used;
    ast_node_t **result = m->program;
    m->program = NULL;
    return result;
}
