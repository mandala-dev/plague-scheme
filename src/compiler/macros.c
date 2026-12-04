#include "expansion_nodes.h"
#include "library.h"
#include "memory.h"
#include "syntax.h"
#include "features.h"
#include "embed/files.h"
#include "runtime/record.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct macro_def {
    struct macro_def *next;
    const char *name;
    ast_node_t *rules;
    macro_env_t *definition_env;
    ast_node_t *owned_form;
    ast_node_t *variable;
    char *imported;
    char *alias;
    ast_node_t *identity;
} macro_def_t;

typedef struct emitted_node {
    struct emitted_node *next;
    ast_node_t node;
} emitted_node_t;

typedef struct included_form {
    struct included_form *next;
    ast_node_t *node;
    char *filename;
} included_form_t;

struct macro_env {
    struct macro_env *parent, *root, *libraries, *next_library;
    macro_def_t *macros;
    emitted_node_t *nodes;
    syntax_storage_t storage;
    unsigned serial;
    int explicit_imports;
    macro_def_t *standard;
    included_form_t *included;
    const char *filename;
    int (*library_available)(void *, ast_node_t *);
    void *library_context;
};

macro_env_t *macro_env_create(const char *filename) {
    macro_env_t *env = compiler_zalloc(sizeof(*env));
    env->root = env;
    env->filename = filename;
    return env;
}

void macro_set_library_query(macro_env_t *env, int (*available)(void *, ast_node_t *), void *context) {
    env->library_available = available;
    env->library_context = context;
}

macro_env_t *macro_library_scope(macro_env_t *root, const char *filename) {
    macro_env_t *env = compiler_zalloc(sizeof(*env));
    env->root = root;
    env->filename = filename;
    env->next_library = root->libraries;
    root->libraries = env;
    return env;
}

static void clear_definitions(macro_env_t *env) {
    while (env->macros) {
        macro_def_t *def = env->macros;
        env->macros = def->next;
        free(def->alias);
        free(def->imported);
        free(def);
    }
}

void macro_env_free(macro_env_t *env) {
    clear_definitions(env);
    while (env->libraries) {
        macro_env_t *library = env->libraries;
        env->libraries = library->next_library;
        clear_definitions(library);
        free(library);
    }
    while (env->nodes) {
        emitted_node_t *cell = env->nodes;
        env->nodes = cell->next;
        free(cell);
    }
    syntax_clear(&env->storage);
    while (env->included) {
        included_form_t *form = env->included;
        env->included = form->next;
        ast_free(form->node);
        free(form->filename);
        free(form);
    }
    while (env->standard) {
        macro_def_t *def = env->standard;
        env->standard = def->next;
        ast_free(def->owned_form);
        free(def->alias);
        free(def->imported);
        free(def);
    }
    free(env);
}

static int named(ast_node_t *node, const char *name) {
    return ast_is_symbol(node) && !strcmp(identifier_key(node), name);
}

static ast_node_t *report(ast_node_t *node, const char *message, char **error) {
    char text[512];
    snprintf(text, sizeof(text), "%s:%d:%d: %s", node->filename ? node->filename : "<syntax>",
             node->line, node->column, message);
    *error = compiler_strdup(text);
    return NULL;
}

static ast_node_t *syntax_head(macro_env_t *env, ast_node_t *form);

static int register_macro(macro_env_t *env, ast_node_t *spec, char **error) {
    if (!ast_is_pair(spec) || !ast_is_symbol(ast_car(spec)) || !ast_is_pair(ast_cdr(spec)) ||
        !ast_is_nil(ast_cdr(ast_cdr(spec)))) {
        report(spec, "expected macro name and transformer", error);
        return -1;
    }
    ast_node_t *rules = ast_car(ast_cdr(spec));
    const char *message = syntax_validate(rules);
    if (!message && !named(syntax_head(env, rules), "syntax-rules")) message = "expected syntax-rules";
    if (message) {
        report(rules, message, error);
        return -1;
    }
    macro_def_t *def = compiler_zalloc(sizeof(*def));
    *def = (macro_def_t){env->macros, identifier_key(ast_car(spec)), rules, env, NULL};
    def->identity = macro_temp(env, spec);
    env->macros = def;
    return 0;
}

int is_define_syntax(ast_node_t *form) {
    return ast_is_pair(form) && named(ast_car(form), "define-syntax");
}

int macro_parse_define_syntax(macro_env_t *env, ast_node_t *form, char **error) {
    return register_macro(env, ast_cdr(form), error);
}

static macro_def_t *find_macro(macro_env_t *env, const char *name) {
    for (; env; env = env->parent)
        for (macro_def_t *def = env->macros; def; def = def->next)
            if (!strcmp(def->name, name) || (def->variable && !strcmp(identifier_key(def->variable), name))) return def;
    return NULL;
}

void macro_require_imports(macro_env_t *env) {
    env->explicit_imports = 1;
}

void macro_import_binding(macro_env_t *env, const char *name, const char *origin) {
    macro_def_t *binding = compiler_zalloc(sizeof(*binding));
    size_t length = strlen(origin) + 1;
    binding->imported = compiler_zalloc(length + strlen(name) + 1);
    memcpy(binding->imported, origin, length);
    binding->name = strcpy(binding->imported + length, name);
    binding->next = env->macros;
    env->macros = binding;
}

void macro_alias(macro_env_t *dest, const char *external, macro_env_t *source, const char *internal) {
    macro_def_t *origin = find_macro(source, internal);
    if (origin->imported) {
        macro_import_binding(dest, external, origin->imported);
        return;
    }
    macro_def_t *alias = compiler_zalloc(sizeof(*alias));
    alias->name = alias->alias = compiler_strdup(external);
    alias->identity = origin->identity;
    alias->rules = origin->rules;
    alias->variable = origin->variable;
    alias->definition_env = origin->definition_env;
    alias->next = dest->macros;
    dest->macros = alias;
}

void macro_print_imports(const macro_env_t *env, FILE *out) {
    for (const macro_def_t *binding = env->macros; binding; binding = binding->next)
        if (binding->imported || binding->alias) fprintf(out, "%s\n", binding->name);
}

void macro_defined_names(macro_env_t *scope, macro_export_fn visit, void *context) {
    for (macro_def_t *b = scope->macros; b; b = b->next)
        if (!b->alias && !b->imported) visit(context, b->name, b->variable, b->rules);
}

static macro_def_t *standard_transformer(macro_env_t *env, const char *name) {
    if (!env->root->standard) {
        static const char source[] =
#include "derived_syntax.inc"
            "(define-syntax guard\n"
            " (syntax-rules ()\n"
            "  ((_ (var clause ...) body ...)\n"
            "   ((call/cc\n"
            "     (lambda (escape)\n"
            "      (with-exception-handler\n"
            "       (lambda (condition)\n"
            "        ((call/cc\n"
            "          (lambda (retry)\n"
            "           (escape\n"
            "            (lambda ()\n"
            "             (let ((var condition))\n"
            "              (%guard-clauses (retry (lambda () (raise-continuable condition))) clause ...))))))))\n"
            "       (lambda ()\n"
            "        (call-with-values (lambda () body ...)\n"
            "         (lambda results (lambda () (apply values results))))))))))))\n"
            "(define-syntax %guard-clauses\n"
            " (syntax-rules (else =>)\n"
            "  ((_ retry) retry)\n"
            "  ((_ retry (else body ...)) (begin body ...))\n"
            "  ((_ retry (test => proc) rest ...)\n"
            "   (let ((v test)) (if v (proc v) (%guard-clauses retry rest ...))))\n"
            "  ((_ retry (test) rest ...)\n"
            "   (let ((v test)) (if v v (%guard-clauses retry rest ...))))\n"
            "  ((_ retry (test body ...) rest ...)\n"
            "   (if test (begin body ...) (%guard-clauses retry rest ...)))))\n"
            "(define-syntax cond (syntax-rules () ((_ clause ...) (%cond clause ...))))"
            "(define-syntax %cond (syntax-rules (else =>)"
            "  ((_) (if #f #f))"
            "  ((_ (else e1 e2 ...)) (begin e1 e2 ...))"
            "  ((_ (test => proc) rest ...)"
            "   (let ((value test)) (if value (proc value) (%cond rest ...))))"
            "  ((_ (test) rest ...)"
            "   (let ((value test)) (if value value (%cond rest ...))))"
            "  ((_ (test e1 e2 ...) rest ...)"
            "   (if test (begin e1 e2 ...) (%cond rest ...)))))"
        ;
        parser_t parser;
        parser_init(&parser, source, "<standard syntax>");
        while (parser.current.type != TOK_EOF) {
            ast_node_t *form = parser_parse(&parser);
            if (!form) return NULL;
            ast_node_t *spec = ast_cdr(form);
            macro_def_t *def = compiler_zalloc(sizeof(*def));
            *def = (macro_def_t){env->root->standard, identifier_key(ast_car(spec)),
                                 ast_car(ast_cdr(spec)), NULL, form};
            env->root->standard = def;
        }
    }
    for (macro_def_t *def = env->root->standard; def; def = def->next)
        if (!strcmp(def->name, name)) return def;
    return NULL;
}

ast_node_t *macro_node(macro_env_t *env, ast_node_t *source) {
    emitted_node_t *cell = compiler_zalloc(sizeof(*cell));
    cell->next = env->root->nodes;
    env->root->nodes = cell;
    cell->node.filename = source->filename;
    cell->node.line = source->line;
    cell->node.column = source->column;
    return &cell->node;
}

ast_node_t *macro_pair(macro_env_t *env, ast_node_t *source, ast_node_t *car, ast_node_t *cdr) {
    ast_node_t *node = macro_node(env, source);
    node->type = AST_PAIR;
    node->value.pair.car = car;
    node->value.pair.cdr = cdr;
    return node;
}

// Keep generated keys outside the UTF-8 identifier repertoire.
ast_node_t *macro_temp(macro_env_t *env, ast_node_t *source) {
    emitted_node_t *cell = compiler_zalloc(sizeof(*cell) + 32);
    cell->next = env->root->nodes;
    env->root->nodes = cell;
    char *key = (char *)(cell + 1);
    snprintf(key, 32, "\xffv%u", ++env->root->serial);
    cell->node = *source;
    cell->node.value.symbol.key = key;
    return &cell->node;
}

static ast_node_t *bind_variable(macro_env_t *env, ast_node_t *id) {
    if (!ast_is_symbol(id)) return id;
    macro_def_t *binding = compiler_zalloc(sizeof(*binding));
    binding->name = identifier_key(id);
    binding->variable = macro_temp(env, id);
    binding->next = env->macros;
    env->macros = binding;
    return binding->variable;
}

static ast_node_t *resolve_variable(macro_env_t *env, ast_node_t *id) {
    if (ast_is_symbol(id) && !strncmp(identifier_key(id), "\xff" "builtin:", 9))
        return macro_keyword(env, id, (char *)identifier_key(id) + 9);
    macro_def_t *b = ast_is_symbol(id) ? find_macro(env, identifier_key(id)) : NULL;
    if (b && b->imported && strcmp(b->imported, identifier_key(id)))
        return macro_keyword(env, id, b->imported);
    return b && b->variable ? b->variable : id;
}

static ast_node_t *syntax_head(macro_env_t *env, ast_node_t *form) {
    ast_node_t *head = ast_car(form);
    if (!ast_is_symbol(head)) return NULL;
    macro_def_t *binding = find_macro(env, identifier_key(head));
    if (!binding) return head;
    if (!binding->imported) return NULL;
    return resolve_variable(env, head);
}

static int valid_parameters(ast_node_t *params, ast_node_t *source, char **error) {
    for (ast_node_t *p = params; !ast_is_nil(p); p = ast_cdr(p)) {
        ast_node_t *id = ast_is_pair(p) ? ast_car(p) : p;
        if (!ast_is_symbol(id)) {
            report(source, "expected a formal parameter name", error);
            return 0;
        }
        for (ast_node_t *q = params; q != p; q = ast_cdr(q)) {
            if (!strcmp(identifier_key(id), identifier_key(ast_car(q)))) {
                report(id, "duplicate formal parameter", error);
                return 0;
            }
        }
        if (!ast_is_pair(p)) break;
    }
    return 1;
}

static ast_node_t *bind_parameters(macro_env_t *env, ast_node_t *params) {
    ast_node_t *result = NULL, **tail = &result;
    while (ast_is_pair(params)) {
        *tail = macro_pair(env, params, bind_variable(env, ast_car(params)), NULL);
        tail = &(*tail)->value.pair.cdr;
        params = ast_cdr(params);
    }
    *tail = bind_variable(env, params);
    return result;
}

typedef struct {
    macro_env_t *env;
    unsigned serial;
    char *key;
    macro_def_t *def;
} invocation_t;

static int same_identifier(void *data, ast_node_t *a, ast_node_t *b) {
    invocation_t *call = data;
    macro_def_t *pattern = find_macro(call->def->definition_env, identifier_key(a));
    macro_def_t *input = find_macro(call->env, identifier_key(b));
    if ((pattern && !pattern->imported) || (input && !input->imported)) {
        if (!pattern || !input) return 0;
        if (pattern->identity) return pattern->identity == input->identity;
        return pattern->variable && pattern->variable == input->variable;
    }
    if (pattern || input) return !strcmp(pattern ? pattern->imported : identifier_key(a),
                                         input ? input->imported : identifier_key(b));
    return a->value.symbol.length == b->value.symbol.length &&
           !memcmp(symbol_name(a), symbol_name(b), a->value.symbol.length);
}

static int auxiliary_identifier(void *data, ast_node_t *id, const char *name) {
    invocation_t *call = data;
    macro_def_t *binding = find_macro(call->def->definition_env, identifier_key(id));
    return binding ? binding->imported && !strcmp(binding->imported, name) : named(id, name);
}

static const char *introduce(void *data, ast_node_t *symbol) {
    invocation_t *call = data;
    const char *name = identifier_key(symbol);
    macro_def_t *visible = find_macro(call->def->definition_env, name);
    if (!visible && call->def->owned_form) {
        macro_def_t *global = find_macro(call->env->root, name);
        if (global && global->imported) visible = global;
    }
    if (visible && visible->imported) {
        macro_def_t *use = find_macro(call->env, visible->imported);
        if (!use || use->imported) return visible->imported;
        free(call->key);
        size_t size = strlen(visible->imported) + 10;
        call->key = compiler_zalloc(size);
        snprintf(call->key, size, "\xff" "builtin:%s", visible->imported);
        return call->key;
    }
    if (visible && visible->variable) return identifier_key(visible->variable);
    if (visible && visible->rules && visible->identity) {
        const char *key = identifier_key(visible->identity);
        if (!find_macro(call->env, key))
            macro_alias(call->env, key, call->def->definition_env, name);
        return key;
    }
    if (call->def->owned_form && (name[0] == '%' || !strcmp(name, "memv") ||
            !strcmp(name, "not") || !strcmp(name, "cons") || !strcmp(name, "append") ||
            !strcmp(name, "list->vector"))) {
        free(call->key);
        size_t size = strlen(name) + 10;
        call->key = compiler_zalloc(size);
        snprintf(call->key, size, "\xffstd:%s", name);
        return call->key;
    }
    if (compiler_standard_identifier(name) && (call->def->owned_form || !call->env->root->explicit_imports))
        return name;
    if (find_macro(call->def->definition_env, name)) return name;
    static const char *const keywords[] = {"if", "begin", "lambda", "let", "let*", "letrec",
        "define", "set!", "quote", "quasiquote", "unquote", "unquote-splicing", "and", "or",
        "cond", "case", "else", "=>", "let-syntax", "letrec-syntax", "syntax-rules"};
    for (size_t i = 0; i < sizeof(keywords) / sizeof(*keywords); i++)
        if (!strcmp(name, keywords[i])) return name;
    free(call->key);
    size_t size = strlen(name) + 32;
    call->key = compiler_zalloc(size);
    snprintf(call->key, size, "\xff%u:%s", call->serial, name);
    return call->key;
}

static ast_node_t *expand(macro_env_t *, ast_node_t *, unsigned, char **);

// Iterate over argument lists. Their tails are never macro invocations.
static ast_node_t *expand_elements(macro_env_t *env, ast_node_t *items, unsigned depth, char **error) {
    ast_node_t *start = items, *result = NULL, **tail = &result;
    for (ast_node_t *p = items; ast_is_pair(p); p = ast_cdr(p)) {
        ast_node_t *child = expand(env, ast_car(p), depth, error);
        if (*error) return NULL;
        if (child == ast_car(p)) continue;
        while (start != p) {
            *tail = macro_pair(env, start, ast_car(start), NULL);
            tail = &(*tail)->value.pair.cdr;
            start = ast_cdr(start);
        }
        *tail = macro_pair(env, p, child, NULL);
        tail = &(*tail)->value.pair.cdr;
        start = ast_cdr(p);
    }
    *tail = start;
    return result;
}

ast_node_t *macro_keyword(macro_env_t *env, ast_node_t *source, char *name) {
    ast_node_t *node = macro_node(env, source);
    node->type = AST_SYMBOL;
    node->value.symbol.name = name;
    node->value.symbol.key = name;
    node->value.symbol.length = strlen(name);
    return node;
}

// Internal variable and procedure definitions occupy fresh recursive locations.
static ast_node_t *expand_definitions(macro_env_t *env, ast_node_t *forms, unsigned depth, char **error) {
    ast_node_t *nil = macro_node(env, forms);
    nil->type = AST_NIL;
    ast_node_t *body = nil, **next_form = &body;
    for (ast_node_t *p = forms; ast_is_pair(p); p = ast_cdr(p)) {
        ast_node_t *form = ast_car(p);
        if (named(syntax_head(env, form), "define-syntax")) continue;
        form = expand(env, form, depth, error);
        if (*error) return NULL;
        if (named(syntax_head(env, form), "define-syntax")) {
            if (register_macro(env, ast_cdr(form), error) < 0) return NULL;
            continue;
        }
        *next_form = macro_pair(env, form, form, nil);
        next_form = &(*next_form)->value.pair.cdr;
    }
    // A begin at the head of a body splices its definitions into the body.
    ast_node_t *flat = nil, **end = &flat;
    int leading = 1;
    while (ast_is_pair(body)) {
        ast_node_t *form = ast_car(body);
        body = ast_cdr(body);
        if (leading && named(ast_car(form), "begin")) {
            ast_node_t *spliced = NULL, **tail = &spliced;
            for (ast_node_t *p = ast_cdr(form); ast_is_pair(p); p = ast_cdr(p)) {
                *tail = macro_pair(env, p, ast_car(p), nil);
                tail = &(*tail)->value.pair.cdr;
            }
            *tail = body;
            body = spliced;
            continue;
        }
        leading = leading && named(ast_car(form), "define");
        *end = macro_pair(env, form, form, nil);
        end = &(*end)->value.pair.cdr;
    }
    body = flat;
    if (!named(ast_car(ast_car(body)), "define")) return body;
    ast_node_t *bindings = nil, **tail = &bindings;
    while (named(ast_car(ast_car(body)), "define")) {
        ast_node_t *form = ast_car(body), *args = ast_cdr(form);
        ast_node_t *target = ast_car(args), *values = ast_cdr(args);
        if (ast_is_pair(target)) {
            ast_node_t *proc = macro_pair(env, form, macro_keyword(env, form, "lambda"),
                                    macro_pair(env, form, ast_cdr(target), values));
            target = ast_car(target);
            values = macro_pair(env, form, proc, nil);
        }
        if (!ast_is_symbol(target) || !ast_is_pair(values) || !ast_is_nil(ast_cdr(values)))
            return report(form, "invalid internal definition", error);
        *tail = macro_pair(env, form, macro_pair(env, form, target, values), nil);
        tail = &(*tail)->value.pair.cdr;
        body = ast_cdr(body);
    }
    ast_node_t *group = macro_pair(env, forms, macro_keyword(env, forms, "letrec*"), macro_pair(env, forms, bindings, body));
    return macro_pair(env, forms, group, nil);
}

static int declare_definition(macro_env_t *env, ast_node_t *form, char **error) {
    ast_node_t *head = syntax_head(env, form), *args = ast_cdr(form);
    if (!head) return 0;
    if (named(head, "begin")) {
        for (; ast_is_pair(args); args = ast_cdr(args))
            if (!declare_definition(env, ast_car(args), error)) return 0;
    } else if (named(head, "define-syntax")) {
        if (register_macro(env, args, error) < 0) return 0;
    } else if (named(head, "define")) {
        ast_node_t *target = ast_car(args);
        bind_variable(env, ast_is_pair(target) ? ast_car(target) : target);
    } else if (named(head, "define-record-type")) {
        bind_variable(env, ast_car(args));
        args = ast_cdr(args);
        bind_variable(env, ast_car(ast_car(args)));
        args = ast_cdr(args);
        bind_variable(env, ast_car(args));
        for (args = ast_cdr(args); ast_is_pair(args); args = ast_cdr(args))
            for (ast_node_t *ids = ast_cdr(ast_car(args)); ast_is_pair(ids); ids = ast_cdr(ids))
                bind_variable(env, ast_car(ids));
    } else if (named(head, "define-values")) {
        ast_node_t *params = ast_car(args);
        for (; ast_is_pair(params); params = ast_cdr(params)) bind_variable(env, ast_car(params));
        bind_variable(env, params);
    } else return 0;
    return 1;
}

static ast_node_t *expand_body(macro_env_t *env, ast_node_t *forms, unsigned depth, char **error) {
    macro_env_t local = {.parent = env, .root = env->root};
    for (ast_node_t *p = forms; ast_is_pair(p); p = ast_cdr(p))
        if (!declare_definition(&local, ast_car(p), error)) break;
    ast_node_t *body = *error ? NULL : expand_definitions(&local, forms, depth, error);
    clear_definitions(&local);
    return body;
}

// A parallel group creates its producers outside every receiver's scope.
static ast_node_t *expand_values_bindings(macro_env_t *env, ast_node_t *expr, unsigned depth,
                                          int sequential, char **error) {
    ast_node_t *args = ast_cdr(expr), *bindings = ast_car(args);
    ast_node_t *nil = macro_node(env, expr);
    nil->type = AST_NIL;
    ast_node_t *producers = nil, **producer_tail = &producers;
    ast_node_t *body = nil, **body_tail = &body;
    macro_env_t local = {.parent = env, .root = env->root};
    for (; ast_is_pair(bindings); bindings = ast_cdr(bindings)) {
        ast_node_t *binding = ast_car(bindings), *values = ast_cdr(binding);
        if (!ast_is_pair(binding) || !ast_is_pair(values) || !ast_is_nil(ast_cdr(values))) {
            clear_definitions(&local);
            return report(expr, "expected formals and a values initializer", error);
        }
        if (!valid_parameters(ast_car(binding), binding, error)) {
            clear_definitions(&local);
            return NULL;
        }
        values = expand_elements(sequential ? &local : env, values, depth + 1, error);
        if (*error) { clear_definitions(&local); return NULL; }
        ast_node_t *lambda = macro_keyword(env, binding, "lambda");
        ast_node_t *producer = macro_pair(env, binding, lambda, macro_pair(env, binding, nil, values));
        if (!sequential) {
            ast_node_t *id = macro_temp(env, macro_keyword(env, binding, "producer"));
            ast_node_t *spec = macro_pair(env, binding, id, macro_pair(env, binding, producer, nil));
            *producer_tail = macro_pair(env, binding, spec, nil);
            producer_tail = &(*producer_tail)->value.pair.cdr;
            producer = id;
        }
        ast_node_t *receiver_body = macro_pair(env, binding, bind_parameters(&local, ast_car(binding)), nil);
        ast_node_t *receiver = macro_pair(env, binding, lambda, receiver_body);
        ast_node_t *operands = macro_pair(env, binding, producer, macro_pair(env, binding, receiver, nil));
        ast_node_t *call = macro_pair(env, binding, macro_keyword(env, binding, "\xffvalues-call"), operands);
        *body_tail = macro_pair(env, binding, call, nil);
        body_tail = &receiver_body->value.pair.cdr;
    }
    if (!ast_is_nil(bindings)) {
        clear_definitions(&local);
        return report(expr, "expected proper values binding list", error);
    }
    *body_tail = expand_body(&local, ast_cdr(args), depth + 1, error);
    clear_definitions(&local);
    return *error ? NULL : macro_pair(env, expr, macro_keyword(env, expr, "let"), macro_pair(env, expr, producers, body));
}

// Save every delivered value before initializing any of the user's locations.
static ast_node_t *expand_define_values(macro_env_t *env, ast_node_t *form, unsigned depth, char **error) {
    ast_node_t *args = ast_cdr(form), *params = ast_car(args), *rhs = ast_cdr(args);
    if (!ast_is_pair(rhs) || !ast_is_nil(ast_cdr(rhs)))
        return report(form, "define-values requires formals and an initializer", error);
    if (!valid_parameters(params, form, error)) return NULL;
    rhs = expand_elements(env, rhs, depth + 1, error);
    if (*error) return NULL;
    ast_node_t *nil = ast_cdr(rhs), *lambda = macro_keyword(env, form, "lambda");
    ast_node_t *define = macro_keyword(env, form, "define");
    ast_node_t *packet = macro_temp(env, macro_keyword(env, form, "values"));
    ast_node_t *producer = macro_pair(env, form, lambda, macro_pair(env, form, nil, rhs));
    ast_node_t *outputs = nil, **out = &outputs, *fields = nil, **field = &fields;
    size_t index = 0;
    for (ast_node_t *p = params; !ast_is_nil(p); p = ast_cdr(p)) {
        ast_node_t *id = ast_is_pair(p) ? ast_car(p) : p;
        if (!ast_is_symbol(id)) return report(form, "expected define-values variable", error);
        *field = macro_pair(env, id, id, nil);
        field = &(*field)->value.pair.cdr;
        ast_node_t *i = macro_node(env, id);
        i->type = AST_FIXNUM;
        i->value.fixnum = index++;
        ast_node_t *operands = macro_pair(env, id, packet, macro_pair(env, id, i, nil));
        ast_node_t *ref = macro_pair(env, id, macro_keyword(env, id, "\xffstd:vector-ref"), operands);
        ast_node_t *target = macro_pair(env, id, resolve_variable(env, id), macro_pair(env, id, ref, nil));
        *out = macro_pair(env, id, macro_pair(env, id, define, target), nil);
        out = &(*out)->value.pair.cdr;
        if (!ast_is_pair(p)) break;
    }
    ast_node_t *vector = macro_pair(env, form, macro_keyword(env, form, "\xffstd:vector"), fields);
    ast_node_t *receiver = macro_pair(env, form, lambda, macro_pair(env, form, params, macro_pair(env, form, vector, nil)));
    ast_node_t *call = macro_pair(env, form, macro_keyword(env, form, "\xffvalues-call"),
                            macro_pair(env, form, producer, macro_pair(env, form, receiver, nil)));
    ast_node_t *save = macro_pair(env, form, define, macro_pair(env, form, packet, macro_pair(env, form, call, nil)));
    return macro_pair(env, form, macro_keyword(env, form, "begin"), macro_pair(env, form, save, outputs));
}

static ast_node_t *index_node(macro_env_t *env, ast_node_t *form, size_t index) {
    ast_node_t *node = macro_node(env, form);
    node->type = AST_FIXNUM;
    node->value.fixnum = index;
    return node;
}

static ast_node_t *definition(macro_env_t *env, ast_node_t *id, ast_node_t *value, ast_node_t *nil) {
    ast_node_t *args = macro_pair(env, id, resolve_variable(env, id), macro_pair(env, id, value, nil));
    return macro_pair(env, id, macro_keyword(env, id, "define"), args);
}

static ast_node_t *record_operation(macro_env_t *env, ast_node_t *id, ast_node_t *type,
                                    record_operation_t op, size_t field, ast_node_t *nil) {
    ast_node_t *offset = macro_pair(env, id, index_node(env, id, field), nil);
    ast_node_t *args = macro_pair(env, id, type, macro_pair(env, id, index_node(env, id, op), offset));
    return definition(env, id, macro_pair(env, id, macro_keyword(env, id, "\xffrecord-proc"), args), nil);
}

static ast_node_t *expand_record(macro_env_t *env, ast_node_t *form, char **error) {
    ast_node_t *args = ast_cdr(form), *type = ast_car(args);
    args = ast_cdr(args);
    ast_node_t *ctor = ast_car(args);
    args = ast_cdr(args);
    ast_node_t *pred = ast_car(args), *fields = ast_cdr(args);
    if (!ast_is_symbol(type) || !ast_is_symbol(ast_car(ctor)) || !ast_is_symbol(pred))
        return report(form, "expected record type, constructor and predicate names", error);
    ast_node_t *nil = macro_node(env, form);
    nil->type = AST_NIL;
    ast_node_t *descriptor = resolve_variable(env, type);
    ast_node_t *operations = macro_pair(env, form, record_operation(env, ast_car(ctor), descriptor, CONSTRUCT, 0, nil),
                                  macro_pair(env, form, record_operation(env, pred, descriptor, PREDICATE, 0, nil), nil));
    ast_node_t **tail = &ast_cdr(operations)->value.pair.cdr;
    size_t count = 0;
    for (ast_node_t *p = fields; !ast_is_nil(p); p = ast_cdr(p), count++) {
        ast_node_t *field = ast_car(p), *names = ast_cdr(field);
        if (!ast_is_symbol(ast_car(field)) || !ast_is_pair(names))
            return report(form, "expected field and accessor", error);
        for (ast_node_t *q = fields; q != p; q = ast_cdr(q))
            if (named(ast_car(ast_car(q)), identifier_key(ast_car(field))))
                return report(field, "duplicate record field", error);
        for (size_t n = 0; !ast_is_nil(names); n++, names = ast_cdr(names)) {
            ast_node_t *id = ast_car(names);
            if (n > 1 || !ast_is_symbol(id)) return report(field, "invalid field accessor or mutator", error);
            *tail = macro_pair(env, id, record_operation(env, id, descriptor, n ? MUTATE : ACCESS, count, nil), nil);
            tail = &(*tail)->value.pair.cdr;
        }
    }
    for (ast_node_t *p = operations; ast_is_pair(p); p = ast_cdr(p)) {
        ast_node_t *op = ast_car(p), *id = ast_car(ast_cdr(op));
        if (named(id, identifier_key(descriptor))) return report(id, "duplicate record binding", error);
        for (ast_node_t *q = operations; q != p; q = ast_cdr(q))
            if (named(ast_car(ast_cdr(ast_car(q))), identifier_key(id)))
                return report(id, "duplicate record binding", error);
    }
    ast_node_t *indices = nil, **next = &indices;
    for (ast_node_t *p = ast_cdr(ctor); !ast_is_nil(p); p = ast_cdr(p)) {
        ast_node_t *id = ast_car(p);
        if (!ast_is_symbol(id)) return report(ctor, "expected constructor field name", error);
        for (ast_node_t *q = ast_cdr(ctor); q != p; q = ast_cdr(q))
            if (named(ast_car(q), identifier_key(id))) return report(id, "duplicate constructor field", error);
        ast_node_t *f = fields;
        size_t index = 0;
        while (ast_is_pair(f) && !named(ast_car(ast_car(f)), identifier_key(id))) {
            index++;
            f = ast_cdr(f);
        }
        if (!ast_is_pair(f)) return report(id, "undeclared constructor field", error);
        *next = macro_pair(env, id, index_node(env, id, index), nil);
        next = &(*next)->value.pair.cdr;
    }
    ast_node_t *order = macro_pair(env, form, macro_keyword(env, form, "\xffstd:vector"), indices);
    ast_node_t *layout = macro_pair(env, form, index_node(env, form, count), macro_pair(env, form, order, nil));
    ast_node_t *make = macro_pair(env, form, macro_keyword(env, form, "\xffrecord-type"), layout);
    return macro_pair(env, form, macro_keyword(env, form, "begin"),
                macro_pair(env, form, definition(env, type, make, nil), operations));
}

static ast_node_t *expand_include(macro_env_t *env, ast_node_t *form, int fold,
                                  unsigned depth, char **error) {
    ast_node_t *paths = ast_cdr(form), *nil = macro_node(env, form);
    nil->type = AST_NIL;
    ast_node_t *body = nil, **tail = &body;
    if (!ast_is_pair(paths)) return report(form, "include expects a filename", error);
    file_resolver_t *files = compiler_zalloc(sizeof(*files));
    const char *parent = form->filename ? form->filename : env->root->filename;
    for (; ast_is_pair(paths) && !*error; paths = ast_cdr(paths)) {
        ast_node_t *path = ast_car(paths);
        const char *filename, *source;
        if (path->type != AST_STRING || memchr(path->value.string.data, 0, path->value.string.length) ||
            !pscm_load_relative(files, parent, path->value.string.data, &filename, &source)) {
            report(path, "could not read include file", error);
            break;
        }
        included_form_t *file = compiler_zalloc(sizeof(*file));
        file->filename = compiler_strdup(filename);
        file->next = env->root->included;
        env->root->included = file;
        filename = file->filename;
        parser_t parser;
        parser_init_case(&parser, source, filename, fold);
        ast_node_t *item;
        while (!*error && (item = parser_parse(&parser))) {
            included_form_t *owner = compiler_zalloc(sizeof(*owner));
            *owner = (included_form_t){env->root->included, item};
            env->root->included = owner;
            if (named(syntax_head(env, item), "define-syntax")) {
                register_macro(env, ast_cdr(item), error);
                continue;
            }
            declare_definition(env, item, error);
            if (*error) break;
            ast_node_t *value = expand(env, item, depth + 1, error);
            if (*error) break;
            *tail = macro_pair(env, item, value, nil);
            tail = &(*tail)->value.pair.cdr;
        }
        if (!*error && parser.had_error) report(path, parser.error_message, error);
    }
    free(files->filename);
    free(files);
    if (!*error && !ast_is_nil(paths)) report(form, "expected proper include filenames", error);
    return *error ? NULL : macro_pair(env, form, macro_keyword(env, form, "begin"), body);
}

static int compiler_library_available(void *unused, ast_node_t *name) {
    (void)unused;
    ast_node_t *tail = ast_cdr(name);
    if (!ast_is_symbol(ast_car(name)) || !ast_is_pair(tail) || !ast_is_symbol(ast_car(tail)) ||
        !ast_is_nil(ast_cdr(tail))) return 0;
    char *parts[] = {symbol_name(ast_car(name)), symbol_name(ast_car(tail))};
    return is_builtin_library(parts, 2);
}

static int missing_library_binding(macro_env_t *env, ast_node_t *id) {
    if (!ast_is_symbol(id) || id->value.symbol.key || !id->filename) return 0;
    macro_env_t *scope = env;
    while (scope->parent) scope = scope->parent;
    return (scope->explicit_imports || scope != scope->root) && !find_macro(env, identifier_key(id)) &&
           compiler_standard_identifier(identifier_key(id));
}

static ast_node_t *expand(macro_env_t *env, ast_node_t *expr, unsigned depth, char **error) {
    ast_node_t *head = ast_car(expr), *args = ast_cdr(expr);
    ast_node_t *ref = ast_is_pair(expr) ? head : expr;
    if (missing_library_binding(env, ref)) {
        char message[256];
        snprintf(message, sizeof(message), "unbound identifier %s in import scope", symbol_name(ref));
        return report(ref, message, error);
    }
    if (!ast_is_pair(expr)) return resolve_variable(env, expr);
    if (depth >= 256) return report(expr, "macro expansion nesting limit exceeded", error);
    macro_def_t *def = ast_is_symbol(head) ? find_macro(env, identifier_key(head)) : NULL;
    int protected_head = ast_is_symbol(head) && !strncmp(identifier_key(head), "\xff" "builtin:", 9);
    if (protected_head) {
        head = resolve_variable(env, head);
        expr = macro_pair(env, expr, head, args);
    }
    if (def && def->imported) {
        if (strcmp(def->imported, identifier_key(head))) {
            protected_head = 1;
            head = macro_keyword(env, head, def->imported);
            expr = macro_pair(env, expr, head, args);
        }
        def = NULL;
    }
    if (def && !def->rules) return expand_elements(env, expr, depth + 1, error);
    if (named(head, "set!") && ast_is_symbol(ast_car(args))) {
        const char *target = identifier_key(ast_car(args));
        macro_def_t *b = find_macro(env, target);
        if (b && (b->imported || b->alias) && !strcmp(b->name, target))
            return report(expr, "cannot assign an imported binding", error);
    }
    if (named(head, "if") || named(head, "set!") || named(head, "quote") ||
        named(head, "define") || named(head, "lambda") || named(head, "let") ||
        named(head, "let*") || named(head, "letrec") || named(head, "letrec*")) {
        size_t n = ast_list_length(args);
        if ((named(head, "if") && (n < 2 || n > 3)) ||
            (named(head, "set!") && (n != 2 || !ast_is_symbol(ast_car(args)))) ||
            (named(head, "quote") && n != 1) ||
            (!named(head, "quote") && n < 2))
            return report(expr, "invalid syntax operands", error);
    }
    if (named(head, "cond-expand")) {
        const char *message;
        ast_node_t *body = select_features(args, env->root->library_available ? env->root->library_available :
                                          compiler_library_available, env->root->library_context, &message);
        if (message) return report(expr, message, error);
        if (!body) { body = macro_node(env, expr); body->type = AST_NIL; }
        ast_node_t *begin = macro_node(env, expr);
        begin->type = AST_SYMBOL;
        begin->value.symbol.name = "begin";
        begin->value.symbol.length = 5;
        body = expand_elements(env, body, depth + 1, error);
        return *error ? NULL : macro_pair(env, expr, begin, body);
    }
    if (named(head, "quote") || named(head, "define-syntax")) return expr;
    if (named(head, "let-syntax") || named(head, "letrec-syntax")) {
        if (!ast_is_pair(args)) return report(expr, "expected local syntax bindings", error);
        macro_env_t local = {.parent = env, .root = env->root};
        ast_node_t *bindings = ast_car(args);
        while (ast_is_pair(bindings)) {
            if (register_macro(&local, ast_car(bindings), error) < 0) break;
            if (named(head, "let-syntax")) local.macros->definition_env = env;
            bindings = ast_cdr(bindings);
        }
        if (!*error && !ast_is_nil(bindings)) report(expr, "expected proper syntax binding list", error);
        ast_node_t *body = *error ? NULL : expand_body(&local, ast_cdr(args), depth + 1, error);
        clear_definitions(&local);
        if (*error) return NULL;
        ast_node_t *let = macro_node(env, expr);
        let->type = AST_SYMBOL;
        let->value.symbol.name = "let";
        let->value.symbol.length = 3;
        ast_node_t *nil = macro_node(env, expr);
        nil->type = AST_NIL;
        return macro_pair(env, expr, let, macro_pair(env, expr, nil, body));
    }
    if (!def && ast_is_symbol(head)) {
        const char *name = identifier_key(head);
        if (named(head, "let") && ast_is_symbol(ast_car(args))) name = "%named-let";
        else if (!strncmp(name, "\xffstd:", 5)) name += 5;
        else if (name[0] == '%') name = "";
        def = standard_transformer(env, name);
    }
    if (def && def->rules) {
        const char *message = NULL;
        invocation_t call = {env, ++env->root->serial, NULL, def};
        syntax_context_t ctx = {.context = &call, .introduce = introduce, .same_identifier = same_identifier,
                                .auxiliary = auxiliary_identifier};
        ast_node_t *out = syntax_apply(&env->root->storage, ctx, def->rules, expr, &message);
        free(call.key);
        if (message) return report(expr, message, error);
        return expand(env, out, depth + 1, error);
    }
    if (named(head, "include") || named(head, "include-ci"))
        return expand_include(env, expr, named(head, "include-ci"), depth, error);
    if (named(head, "syntax-error")) {
        ast_node_t *message = ast_car(args);
        return report(expr, message && message->type == AST_STRING ? message->value.string.data
                                                                  : "syntax-error requires a message", error);
    }
    if (named(head, "parameterize")) {
        ast_node_t *nil = macro_node(env, expr);
        nil->type = AST_NIL;
        ast_node_t *pairs = nil, **tail = &pairs;
        ast_node_t *specs = ast_car(args);
        for (; ast_is_pair(specs); specs = ast_cdr(specs)) {
            ast_node_t *spec = ast_car(specs);
            if (!ast_is_pair(spec) || !ast_is_pair(ast_cdr(spec)) || !ast_is_nil(ast_cdr(ast_cdr(spec))))
                return report(expr, "expected parameter and value", error);
            ast_node_t *operands = expand_elements(env, spec, depth + 1, error);
            if (*error) return NULL;
            ast_node_t *binding = macro_pair(env, spec, macro_keyword(env, spec, "\xffstd:cons"), operands);
            *tail = macro_pair(env, spec, binding, nil);
            tail = &(*tail)->value.pair.cdr;
        }
        if (!ast_is_nil(specs)) return report(expr, "expected proper parameter binding list", error);
        ast_node_t *body = expand_body(env, ast_cdr(args), depth + 1, error);
        if (*error) return NULL;
        ast_node_t *thunk = macro_pair(env, expr, macro_keyword(env, expr, "lambda"), macro_pair(env, expr, nil, body));
        if (ast_is_nil(pairs)) return macro_pair(env, expr, thunk, nil);
        ast_node_t *list = macro_pair(env, expr, macro_keyword(env, expr, "\xffstd:list"), pairs);
        return macro_pair(env, expr, macro_keyword(env, expr, "\xff%parameterize"),
                    macro_pair(env, expr, thunk, macro_pair(env, expr, list, nil)));
    }
    if (named(head, "delay") || named(head, "delay-force")) {
        if (!ast_is_pair(args) || !ast_is_nil(ast_cdr(args)))
            return report(expr, "expected one delayed expression", error);
        ast_node_t *nil = ast_cdr(args);
        ast_node_t *body = expand_elements(env, args, depth + 1, error);
        if (*error) return NULL;
        ast_node_t *thunk = macro_pair(env, expr, macro_keyword(env, expr, "lambda"), macro_pair(env, expr, nil, body));
        ast_node_t *op = macro_keyword(env, expr, named(head, "delay") ? "\xffpromise" : "\xfflazy");
        return macro_pair(env, expr, op, macro_pair(env, expr, thunk, nil));
    }
    if (named(head, "define-record-type")) return expand_record(env, expr, error);
    if (named(head, "define-values")) return expand_define_values(env, expr, depth, error);
    if (named(head, "case-lambda")) {
        ast_node_t *clauses = NULL, **tail = &clauses;
        for (; ast_is_pair(args); args = ast_cdr(args)) {
            ast_node_t *clause = ast_car(args);
            if (!ast_is_pair(clause) || !ast_is_pair(ast_cdr(clause)))
                return report(expr, "invalid case-lambda clause", error);
            macro_env_t local = {.parent = env, .root = env->root};
            if (!valid_parameters(ast_car(clause), clause, error)) return NULL;
            ast_node_t *formals = bind_parameters(&local, ast_car(clause));
            ast_node_t *body = expand_body(&local, ast_cdr(clause), depth + 1, error);
            clear_definitions(&local);
            if (*error) return NULL;
            *tail = macro_pair(env, clause, macro_pair(env, clause, formals, body), NULL);
            tail = &(*tail)->value.pair.cdr;
        }
        if (!ast_is_nil(args)) return report(expr, "expected proper case-lambda clauses", error);
        *tail = args;
        return macro_pair(env, expr, head, clauses);
    }
    if (named(head, "let-values") || named(head, "let*-values"))
        return expand_values_bindings(env, expr, depth, named(head, "let*-values"), error);
    if ((named(head, "let") || named(head, "let*") || named(head, "letrec") ||
         named(head, "letrec*")) && ast_is_pair(args)) {
        ast_node_t *bindings = ast_car(args), *result = NULL, **tail = &result;
        macro_env_t local = {.parent = env, .root = env->root};
        int recursive = named(head, "letrec") || named(head, "letrec*");
        int parallel = named(head, "let");
        if (recursive)
            for (ast_node_t *p = bindings; ast_is_pair(p); p = ast_cdr(p))
                bind_variable(&local, ast_car(ast_car(p)));
        for (; ast_is_pair(bindings); bindings = ast_cdr(bindings)) {
            ast_node_t *binding = ast_car(bindings);
            if (!ast_is_pair(binding) || !ast_is_symbol(ast_car(binding)) ||
                !ast_is_pair(ast_cdr(binding)) || !ast_is_nil(ast_cdr(ast_cdr(binding)))) {
                clear_definitions(&local);
                return report(expr, "expected variable and initializer", error);
            }
            ast_node_t *init = expand_elements(parallel ? env : &local, ast_cdr(binding), depth + 1, error);
            if (*error) { clear_definitions(&local); return NULL; }
            ast_node_t *id = recursive ? resolve_variable(&local, ast_car(binding))
                                       : bind_variable(&local, ast_car(binding));
            *tail = macro_pair(env, binding, macro_pair(env, binding, id, init), NULL);
            tail = &(*tail)->value.pair.cdr;
        }
        if (!ast_is_nil(bindings)) {
            clear_definitions(&local);
            return report(expr, "expected proper binding list", error);
        }
        *tail = bindings;
        ast_node_t *body = expand_body(&local, ast_cdr(args), depth + 1, error);
        clear_definitions(&local);
        return *error ? NULL : macro_pair(env, expr, head, macro_pair(env, args, result, body));
    }
    if ((named(head, "define") || named(head, "lambda")) && ast_is_pair(args)) {
        macro_env_t local = {.parent = env, .root = env->root};
        ast_node_t *target = ast_car(args);
        int procedure = named(head, "lambda") || ast_is_pair(target);
        if (named(head, "define")) {
            ast_node_t *id = procedure ? ast_car(target) : target;
            macro_def_t *binding = ast_is_symbol(id) ? find_macro(env, identifier_key(id)) : NULL;
            if (binding && (binding->imported || binding->alias))
                return report(expr, "cannot redefine an imported binding", error);
        }
        ast_node_t *params = named(head, "lambda") ? target : ast_cdr(target);
        if (procedure && !valid_parameters(params, expr, error)) return NULL;
        if (!named(head, "lambda") && (!ast_is_symbol(procedure ? ast_car(target) : target) ||
                (!procedure && ast_list_length(args) != 2)))
            return report(expr, "invalid definition", error);
        if (named(head, "lambda")) target = bind_parameters(&local, target);
        else if (procedure)
            target = macro_pair(env, target, resolve_variable(env, ast_car(target)),
                          bind_parameters(&local, ast_cdr(target)));
        else target = resolve_variable(env, target);
        ast_node_t *body = procedure ? expand_body(&local, ast_cdr(args), depth + 1, error)
                                     : expand_elements(env, ast_cdr(args), depth + 1, error);
        clear_definitions(&local);
        return *error ? NULL : macro_pair(env, expr, head, macro_pair(env, args, target, body));
    }
    if (protected_head) {
        ast_node_t *operands = expand_elements(env, args, depth + 1, error);
        return *error ? NULL : macro_pair(env, expr, head, operands);
    }
    return expand_elements(env, expr, depth + 1, error);
}

ast_node_t *macro_expand(macro_env_t *env, ast_node_t *expr, char **error) {
    return expand(env, expr, 0, error);
}

static void reserve_global(macro_env_t *env, ast_node_t *id, int expanded) {
    if (ast_is_symbol(id) && !find_macro(env, identifier_key(id))) {
        bind_variable(env, id);
        if (expanded) env->macros->variable = id;
    }
}

static void declare_global(macro_env_t *env, ast_node_t *form, int expanded) {
    ast_node_t *head = syntax_head(env, form), *args = ast_cdr(form), *target = ast_car(args);
    if (named(head, "begin")) {
        for (ast_node_t *p = args; ast_is_pair(p); p = ast_cdr(p))
            declare_global(env, ast_car(p), expanded);
    } else if (named(head, "define")) {
        reserve_global(env, ast_is_pair(target) ? ast_car(target) : target, expanded);
    } else if (named(head, "define-values")) {
        for (; ast_is_pair(target); target = ast_cdr(target)) reserve_global(env, ast_car(target), expanded);
        reserve_global(env, target, expanded);
    } else if (named(head, "define-record-type")) {
        reserve_global(env, target, expanded);
        args = ast_cdr(args);
        reserve_global(env, ast_car(ast_car(args)), expanded);
        args = ast_cdr(args);
        reserve_global(env, ast_car(args), expanded);
        for (args = ast_cdr(args); ast_is_pair(args); args = ast_cdr(args))
            for (ast_node_t *p = ast_cdr(ast_car(args)); ast_is_pair(p); p = ast_cdr(p))
                reserve_global(env, ast_car(p), expanded);
    }
}

typedef struct {
    ast_node_t **items;
    size_t size, capacity;
} program_t;

static void expand_program_form(macro_env_t *env, program_t *program, ast_node_t *form,
                                int expanded, char **error) {
    ast_node_t *head = syntax_head(env, form);
    if (named(head, "import")) return;
    if (named(head, "begin")) {
        for (ast_node_t *p = ast_cdr(form); ast_is_pair(p) && !*error; p = ast_cdr(p))
            expand_program_form(env, program, ast_car(p), expanded, error);
    } else if (named(head, "define-syntax")) {
        macro_parse_define_syntax(env, form, error);
    } else if (!is_define_library(form)) {
        if (!expanded) {
            ast_node_t *result = macro_expand(env, form, error);
            if (!*error) expand_program_form(env, program, result, 1, error);
            return;
        }
        declare_global(env, form, 1);
        if (program->size == program->capacity) {
            program->capacity *= 2;
            ast_node_t **items = compiler_zalloc(program->capacity * sizeof(*items));
            memcpy(items, program->items, program->size * sizeof(*items));
            free(program->items);
            program->items = items;
        }
        program->items[program->size++] = form;
    }
}

ast_node_t **macro_expand_toplevel(macro_env_t *env, ast_node_t **forms,
                                    size_t count, size_t *out_count, char **error) {
    program_t program = {.capacity = count + 1};
    program.items = compiler_zalloc(program.capacity * sizeof(*program.items));
    for (size_t i = 0; i < count && !*error; i++) declare_global(env, forms[i], 0);
    for (size_t i = 0; i < count && !*error; i++)
        expand_program_form(env, &program, forms[i], 0, error);
    if (*error) { free(program.items); return NULL; }
    *out_count = program.size;
    return program.items;
}
