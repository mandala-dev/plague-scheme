#include "macros.h"
#include "library.h"
#include "memory.h"
#include "syntax.h"
#include "features.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct macro_def {
    struct macro_def *next;
    const char *name;
    ast_node_t *rules;
} macro_def_t;

typedef struct emitted_node {
    struct emitted_node *next;
    ast_node_t node;
} emitted_node_t;

struct macro_env {
    struct macro_env *parent, *root;
    macro_def_t *macros;
    emitted_node_t *nodes;
    syntax_storage_t storage;
    unsigned serial;
};

macro_env_t *macro_env_create(void) {
    macro_env_t *env = compiler_zalloc(sizeof(*env));
    env->root = env;
    return env;
}

static void clear_definitions(macro_env_t *env) {
    while (env->macros) {
        macro_def_t *def = env->macros;
        env->macros = def->next;
        free(def);
    }
}

void macro_env_free(macro_env_t *env) {
    clear_definitions(env);
    while (env->nodes) {
        emitted_node_t *cell = env->nodes;
        env->nodes = cell->next;
        free(cell);
    }
    syntax_clear(&env->storage);
    free(env);
}

static int named(ast_node_t *node, const char *name) {
    return ast_is_symbol(node) && !strcmp(identifier_key(node), name);
}

static ast_node_t *report(ast_node_t *node, const char *message, char **error) {
    char text[512];
    snprintf(text, sizeof(text), "line %d, column %d: %s", node->line, node->column, message);
    *error = compiler_strdup(text);
    return NULL;
}

static int register_macro(macro_env_t *env, ast_node_t *spec, char **error) {
    if (!ast_is_pair(spec) || !ast_is_symbol(ast_car(spec)) || !ast_is_pair(ast_cdr(spec)) ||
        !ast_is_nil(ast_cdr(ast_cdr(spec)))) {
        report(spec, "expected macro name and transformer", error);
        return -1;
    }
    ast_node_t *rules = ast_car(ast_cdr(spec));
    const char *message = syntax_validate(rules);
    if (!message && !named(ast_car(rules), "syntax-rules")) message = "expected syntax-rules";
    if (message) {
        report(rules, message, error);
        return -1;
    }
    macro_def_t *def = compiler_zalloc(sizeof(*def));
    *def = (macro_def_t){env->macros, identifier_key(ast_car(spec)), rules};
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
            if (!strcmp(def->name, name)) return def;
    return NULL;
}

static ast_node_t *new_node(macro_env_t *env, ast_node_t *source) {
    emitted_node_t *cell = compiler_zalloc(sizeof(*cell));
    cell->next = env->root->nodes;
    env->root->nodes = cell;
    cell->node.line = source->line;
    cell->node.column = source->column;
    return &cell->node;
}

static ast_node_t *pair(macro_env_t *env, ast_node_t *source, ast_node_t *car, ast_node_t *cdr) {
    ast_node_t *node = new_node(env, source);
    node->type = AST_PAIR;
    node->value.pair.car = car;
    node->value.pair.cdr = cdr;
    return node;
}

typedef struct {
    macro_env_t *env;
    unsigned serial;
    char *key;
} invocation_t;

static int same_identifier(void *data, ast_node_t *a, ast_node_t *b) {
    (void)data;
    return !strcmp(identifier_key(a), identifier_key(b));
}

static const char *introduce(void *data, ast_node_t *symbol) {
    invocation_t *call = data;
    const char *name = identifier_key(symbol);
    char *base[] = {"scheme", "base"};
    size_t count;
    const char **exports = get_builtin_exports(base, 2, &count);
    for (size_t i = 0; i < count; i++) if (!strcmp(name, exports[i])) return name;
    if (find_macro(call->env, name)) return name;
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
            *tail = pair(env, start, ast_car(start), NULL);
            tail = &(*tail)->value.pair.cdr;
            start = ast_cdr(start);
        }
        *tail = pair(env, p, child, NULL);
        tail = &(*tail)->value.pair.cdr;
        start = ast_cdr(p);
    }
    *tail = start;
    return result;
}

static int compiler_library_available(void *unused, ast_node_t *name) {
    (void)unused;
    ast_node_t *tail = ast_cdr(name);
    if (!ast_is_symbol(ast_car(name)) || !ast_is_pair(tail) || !ast_is_symbol(ast_car(tail)) ||
        !ast_is_nil(ast_cdr(tail))) return 0;
    char *parts[] = {symbol_name(ast_car(name)), symbol_name(ast_car(tail))};
    return is_builtin_library(parts, 2);
}

static ast_node_t *expand(macro_env_t *env, ast_node_t *expr, unsigned depth, char **error) {
    if (!ast_is_pair(expr)) return expr;
    if (depth >= 256) return report(expr, "macro expansion nesting limit exceeded", error);
    ast_node_t *head = ast_car(expr), *args = ast_cdr(expr);
    if (named(head, "cond-expand")) {
        const char *message;
        ast_node_t *body = select_features(args, compiler_library_available, NULL, &message);
        if (message) return report(expr, message, error);
        if (!body) { body = new_node(env, expr); body->type = AST_NIL; }
        ast_node_t *begin = new_node(env, expr);
        begin->type = AST_SYMBOL;
        begin->value.symbol.name = "begin";
        begin->value.symbol.length = 5;
        body = expand_elements(env, body, depth + 1, error);
        return *error ? NULL : pair(env, expr, begin, body);
    }
    if (named(head, "quote") || named(head, "define-syntax")) return expr;
    if (named(head, "let-syntax") || named(head, "letrec-syntax")) {
        if (!ast_is_pair(args)) return report(expr, "expected local syntax bindings", error);
        macro_env_t local = {.parent = env, .root = env->root};
        ast_node_t *bindings = ast_car(args);
        while (ast_is_pair(bindings)) {
            if (register_macro(&local, ast_car(bindings), error) < 0) break;
            bindings = ast_cdr(bindings);
        }
        if (!*error && !ast_is_nil(bindings)) report(expr, "expected proper syntax binding list", error);
        ast_node_t *body = *error ? NULL : expand_elements(&local, ast_cdr(args), depth + 1, error);
        clear_definitions(&local);
        if (*error) return NULL;
        ast_node_t *let = new_node(env, expr);
        let->type = AST_SYMBOL;
        let->value.symbol.name = "let";
        let->value.symbol.length = 3;
        ast_node_t *nil = new_node(env, expr);
        nil->type = AST_NIL;
        return pair(env, expr, let, pair(env, expr, nil, body));
    }
    macro_def_t *def = ast_is_symbol(head) ? find_macro(env, identifier_key(head)) : NULL;
    if (def) {
        const char *message = NULL;
        invocation_t call = {env, ++env->root->serial, NULL};
        syntax_context_t ctx = {.context = &call, .introduce = introduce, .same_identifier = same_identifier};
        ast_node_t *out = syntax_apply(&env->root->storage, ctx, def->rules, expr, &message);
        free(call.key);
        if (message) return report(expr, message, error);
        return expand(env, out, depth + 1, error);
    }
    if ((named(head, "define") || named(head, "lambda")) && ast_is_pair(args)) {
        ast_node_t *body = expand_elements(env, ast_cdr(args), depth + 1, error);
        if (*error) return NULL;
        return body == ast_cdr(args) ? expr : pair(env, expr, head, pair(env, args, ast_car(args), body));
    }
    return expand_elements(env, expr, depth + 1, error);
}

ast_node_t *macro_expand(macro_env_t *env, ast_node_t *expr, char **error) {
    return expand(env, expr, 0, error);
}

ast_node_t **macro_expand_toplevel(macro_env_t *env, ast_node_t **forms,
                                    size_t count, size_t *out_count, char **error) {
    ast_node_t **result = compiler_zalloc((count + 1) * sizeof(*result));
    *out_count = 0;
    for (size_t i = 0; i < count; i++) {
        if (is_define_syntax(forms[i])) macro_parse_define_syntax(env, forms[i], error);
        else if (!is_define_library(forms[i])) result[(*out_count)++] = macro_expand(env, forms[i], error);
        if (*error) { free(result); return NULL; }
    }
    return result;
}
