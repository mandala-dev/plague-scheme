#include "macros.h"
#include "library.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// Helper: duplicate a string
static char *xstrdup(const char *s) {
    size_t len = strlen(s) + 1;
    char *p = malloc(len);
    if (p) memcpy(p, s, len);
    return p;
}

// Helper: format error with source location
static char *format_error(ast_node_t *node, const char *msg) {
    char buf[512];
    if (node && node->line > 0 && node->line < 1000000) {  // Sanity check
        snprintf(buf, sizeof(buf), "line %d, column %d: %s", node->line, node->column, msg);
    } else {
        snprintf(buf, sizeof(buf), "%s", msg);
    }
    return xstrdup(buf);
}

// Helper: allocate with zero-initialization
static void *xmalloc(size_t size) {
    void *p = malloc(size);
    if (p) memset(p, 0, size);
    return p;
}

// Helper: reallocate
static void *xrealloc(void *p, size_t size) {
    return realloc(p, size);
}

// Check if symbol is in literals list
static int is_literal(macro_def_t *macro, const char *name) {
    for (size_t i = 0; i < macro->num_literals; i++) {
        if (strcmp(macro->literals[i], name) == 0) return 1;
    }
    return 0;
}

// Check if symbol is the ellipsis
static int is_ellipsis(ast_node_t *node) {
    return ast_is_symbol(node) && strcmp(symbol_name(node), "...") == 0;
}

// Check if a symbol is a pattern variable (not a literal, not ellipsis, not _)
static int is_pattern_variable(macro_def_t *macro, ast_node_t *node) {
    if (!ast_is_symbol(node)) return 0;
    const char *name = symbol_name(node);
    if (strcmp(name, "...") == 0) return 0;
    if (strcmp(name, "_") == 0) return 0;
    if (is_literal(macro, name)) return 0;
    return 1;
}

//==============================================================================
// Pattern Variable Bindings
//==============================================================================

typedef struct binding {
    char *name;
    ast_node_t *value;      // For non-ellipsis: single value
    ast_node_t **values;    // For ellipsis: array of values
    size_t num_values;
    int is_ellipsis;        // True if this is an ellipsis binding
    struct binding *next;
} binding_t;

typedef struct bindings {
    binding_t *first;
} bindings_t;

static bindings_t *bindings_create(void) {
    return xmalloc(sizeof(bindings_t));
}

static void bindings_free(bindings_t *b) {
    binding_t *cur = b->first;
    while (cur) {
        binding_t *next = cur->next;
        free(cur->name);
        if (cur->values) free(cur->values);
        free(cur);
        cur = next;
    }
    free(b);
}

static void bindings_add(bindings_t *b, const char *name, ast_node_t *value) {
    binding_t *bind = xmalloc(sizeof(binding_t));
    bind->name = xstrdup(name);
    bind->value = value;
    bind->is_ellipsis = 0;
    bind->next = b->first;
    b->first = bind;
}

static void bindings_add_ellipsis(bindings_t *b, const char *name,
                                   ast_node_t **values, size_t count) {
    binding_t *bind = xmalloc(sizeof(binding_t));
    bind->name = xstrdup(name);
    bind->values = xmalloc(count * sizeof(ast_node_t *));
    memcpy(bind->values, values, count * sizeof(ast_node_t *));
    bind->num_values = count;
    bind->is_ellipsis = 1;
    bind->next = b->first;
    b->first = bind;
}

static binding_t *bindings_lookup(bindings_t *b, const char *name) {
    for (binding_t *cur = b->first; cur; cur = cur->next) {
        if (strcmp(cur->name, name) == 0) return cur;
    }
    return NULL;
}

//==============================================================================
// Pattern Matching
//==============================================================================

// Forward declaration
static int pattern_match(macro_def_t *macro, ast_node_t *pattern,
                         ast_node_t *input, bindings_t *bindings);

// Collect pattern variables from a pattern (for ellipsis matching)
static void collect_pattern_vars(macro_def_t *macro, ast_node_t *pattern,
                                  char ***vars, size_t *count, size_t *cap) {
    if (ast_is_symbol(pattern)) {
        if (is_pattern_variable(macro, pattern)) {
            const char *name = symbol_name(pattern);
            // Check if already collected
            for (size_t i = 0; i < *count; i++) {
                if (strcmp((*vars)[i], name) == 0) return;
            }
            if (*count >= *cap) {
                *cap = (*cap == 0) ? 8 : *cap * 2;
                *vars = xrealloc(*vars, *cap * sizeof(char *));
            }
            (*vars)[(*count)++] = xstrdup(name);
        }
    } else if (ast_is_pair(pattern)) {
        collect_pattern_vars(macro, ast_car(pattern), vars, count, cap);
        collect_pattern_vars(macro, ast_cdr(pattern), vars, count, cap);
    }
}

// Match a list pattern with ellipsis: (a b c ...)
// pattern is the pattern element before ..., rest is any patterns after ellipsis
static int match_ellipsis(macro_def_t *macro, ast_node_t *pattern,
                          ast_node_t *rest_pattern, ast_node_t *input,
                          bindings_t *bindings) {
    // Collect all pattern variables in the ellipsis pattern
    char **vars = NULL;
    size_t var_count = 0, var_cap = 0;
    collect_pattern_vars(macro, pattern, &vars, &var_count, &var_cap);

    // Count how many elements we need for the rest pattern
    size_t rest_count = 0;
    ast_node_t *r = rest_pattern;
    while (ast_is_pair(r)) {
        rest_count++;
        r = ast_cdr(r);
    }

    // Count input elements
    size_t input_count = 0;
    ast_node_t *i = input;
    while (ast_is_pair(i)) {
        input_count++;
        i = ast_cdr(i);
    }

    // How many elements for ellipsis?
    if (input_count < rest_count) {
        // Not enough elements
        for (size_t j = 0; j < var_count; j++) free(vars[j]);
        free(vars);
        return 0;
    }
    size_t ellipsis_count = input_count - rest_count;

    // Create arrays for each pattern variable
    ast_node_t ***var_values = xmalloc(var_count * sizeof(ast_node_t **));
    for (size_t j = 0; j < var_count; j++) {
        var_values[j] = xmalloc(ellipsis_count * sizeof(ast_node_t *));
    }

    // Match each ellipsis element
    i = input;
    for (size_t idx = 0; idx < ellipsis_count; idx++) {
        ast_node_t *elem = ast_car(i);
        bindings_t *temp_bindings = bindings_create();

        if (!pattern_match(macro, pattern, elem, temp_bindings)) {
            bindings_free(temp_bindings);
            for (size_t j = 0; j < var_count; j++) {
                free(var_values[j]);
                free(vars[j]);
            }
            free(var_values);
            free(vars);
            return 0;
        }

        // Extract values for each variable
        for (size_t j = 0; j < var_count; j++) {
            binding_t *b = bindings_lookup(temp_bindings, vars[j]);
            if (b && !b->is_ellipsis) {
                var_values[j][idx] = b->value;
            } else {
                var_values[j][idx] = ast_nil();
            }
        }
        bindings_free(temp_bindings);
        i = ast_cdr(i);
    }

    // Add ellipsis bindings
    for (size_t j = 0; j < var_count; j++) {
        bindings_add_ellipsis(bindings, vars[j], var_values[j], ellipsis_count);
        free(var_values[j]);
        free(vars[j]);
    }
    free(var_values);
    free(vars);

    // Match rest of pattern
    if (ast_is_nil(rest_pattern)) {
        return ast_is_nil(i);
    }
    return pattern_match(macro, rest_pattern, i, bindings);
}

// Main pattern matching function
static int pattern_match(macro_def_t *macro, ast_node_t *pattern,
                         ast_node_t *input, bindings_t *bindings) {
    // Underscore matches anything
    if (ast_is_symbol(pattern) && strcmp(symbol_name(pattern), "_") == 0) {
        return 1;
    }

    // Pattern variable: bind to input
    if (is_pattern_variable(macro, pattern)) {
        bindings_add(bindings, symbol_name(pattern), input);
        return 1;
    }

    // Literal symbol: must match exactly
    if (ast_is_symbol(pattern)) {
        if (!ast_is_symbol(input)) return 0;
        return strcmp(symbol_name(pattern), symbol_name(input)) == 0;
    }

    // Nil matches nil
    if (ast_is_nil(pattern)) {
        return ast_is_nil(input);
    }

    // Pair pattern
    if (ast_is_pair(pattern)) {
        // Check for ellipsis: (elem ...)
        ast_node_t *cdr = ast_cdr(pattern);
        if (ast_is_pair(cdr) && is_ellipsis(ast_car(cdr))) {
            // Ellipsis pattern
            ast_node_t *rest = ast_cdr(cdr);  // Patterns after ellipsis
            return match_ellipsis(macro, ast_car(pattern), rest, input, bindings);
        }

        // Regular pair: match car and cdr
        if (!ast_is_pair(input)) return 0;
        if (!pattern_match(macro, ast_car(pattern), ast_car(input), bindings)) {
            return 0;
        }
        return pattern_match(macro, ast_cdr(pattern), ast_cdr(input), bindings);
    }

    // Other literals (numbers, strings, etc.)
    if (pattern->type == AST_FIXNUM && input->type == AST_FIXNUM) {
        return pattern->value.fixnum == input->value.fixnum;
    }
    if (pattern->type == AST_BOOLEAN && input->type == AST_BOOLEAN) {
        return pattern->value.boolean == input->value.boolean;
    }
    if (pattern->type == AST_STRING && input->type == AST_STRING) {
        if (pattern->value.string.length != input->value.string.length) return 0;
        return memcmp(pattern->value.string.data, input->value.string.data,
                      pattern->value.string.length) == 0;
    }

    return 0;
}

//==============================================================================
// Template Instantiation
//==============================================================================

// Check if a symbol is a special form (should not be renamed)
static int is_special_form(const char *name) {
    static const char *specials[] = {
        "if", "begin", "lambda", "let", "let*", "letrec", "define",
        "set!", "quote", "quasiquote", "unquote", "unquote-splicing",
        "call/cc", "call-with-current-continuation", "values", "call-with-values",
        "cond", "case", "and", "or", "when", "unless", "do",
        "else", "=>",  // cond keywords
        NULL
    };
    for (const char **s = specials; *s; s++) {
        if (strcmp(name, *s) == 0) return 1;
    }
    return 0;
}

// Rename map for hygiene (maps original names to hygienic names)
typedef struct rename_entry {
    char *original;
    char *hygienic;
    struct rename_entry *next;
} rename_entry_t;

typedef struct rename_map {
    rename_entry_t *first;
    int counter;
} rename_map_t;

static rename_map_t *rename_map_create(void) {
    return xmalloc(sizeof(rename_map_t));
}

static void rename_map_free(rename_map_t *m) {
    rename_entry_t *cur = m->first;
    while (cur) {
        rename_entry_t *next = cur->next;
        free(cur->original);
        free(cur->hygienic);
        free(cur);
        cur = next;
    }
    free(m);
}

static const char *rename_map_get(rename_map_t *m, const char *original) {
    for (rename_entry_t *e = m->first; e; e = e->next) {
        if (strcmp(e->original, original) == 0) return e->hygienic;
    }
    return NULL;
}

static const char *rename_map_add(rename_map_t *m, macro_env_t *env, const char *original) {
    // Check if already mapped
    const char *existing = rename_map_get(m, original);
    if (existing) return existing;

    // Create new mapping
    char buf[256];
    snprintf(buf, sizeof(buf), "%s#%d", original, env->global_hygiene_counter++);

    rename_entry_t *e = xmalloc(sizeof(rename_entry_t));
    e->original = xstrdup(original);
    e->hygienic = xstrdup(buf);
    e->next = m->first;
    m->first = e;

    return e->hygienic;
}

// Forward declaration with rename_map
static ast_node_t *instantiate_template_r(macro_env_t *env, macro_def_t *macro,
                                           ast_node_t *template, bindings_t *bindings,
                                           size_t ellipsis_index, rename_map_t *renames,
                                           char **error);

// Instantiate ellipsis with rename map
static ast_node_t *instantiate_ellipsis_r(macro_env_t *env, macro_def_t *macro,
                                           ast_node_t *template, bindings_t *bindings,
                                           rename_map_t *renames, char **error) {
    // Find how many repetitions we need
    size_t count = 0;
    char **vars = NULL;
    size_t var_count = 0, var_cap = 0;
    collect_pattern_vars(macro, template, &vars, &var_count, &var_cap);

    for (size_t i = 0; i < var_count; i++) {
        binding_t *b = bindings_lookup(bindings, vars[i]);
        if (b && b->is_ellipsis) {
            count = b->num_values;
            break;
        }
    }

    for (size_t i = 0; i < var_count; i++) free(vars[i]);
    free(vars);

    // Build list of instantiations
    ast_node_t *result = ast_nil();
    ast_node_t **tail = &result;

    for (size_t i = 0; i < count; i++) {
        ast_node_t *inst = instantiate_template_r(env, macro, template, bindings,
                                                   i, renames, error);
        if (*error) return NULL;
        *tail = ast_pair(inst, ast_nil());
        tail = &((*tail)->value.pair.cdr);
    }

    return result;
}

// Main template instantiation with rename tracking
static ast_node_t *instantiate_template_r(macro_env_t *env, macro_def_t *macro,
                                           ast_node_t *template, bindings_t *bindings,
                                           size_t ellipsis_index, rename_map_t *renames,
                                           char **error) {
    // Symbol: check if it's a pattern variable
    if (ast_is_symbol(template)) {
        const char *name = symbol_name(template);
        binding_t *b = bindings_lookup(bindings, name);
        if (b) {
            if (b->is_ellipsis) {
                if (ellipsis_index < b->num_values) {
                    return b->values[ellipsis_index];
                }
                return ast_nil();
            }
            return b->value;
        }
        // Not a pattern variable - apply hygiene for introduced identifiers
        // Don't rename special forms or ellipsis
        if (!is_special_form(name) && strcmp(name, "...") != 0) {
            // This is an introduced identifier - get/create hygienic name
            const char *hygienic = rename_map_add(renames, env, name);
            return ast_symbol(hygienic, strlen(hygienic));
        }
        return template;
    }

    // Nil
    if (ast_is_nil(template)) {
        return ast_nil();
    }

    // Pair
    if (ast_is_pair(template)) {
        ast_node_t *car = ast_car(template);
        ast_node_t *cdr = ast_cdr(template);

        // Check for ellipsis after car
        if (ast_is_pair(cdr) && is_ellipsis(ast_car(cdr))) {
            // Expand ellipsis
            ast_node_t *expanded = instantiate_ellipsis_r(env, macro, car, bindings,
                                                           renames, error);
            if (*error) return NULL;

            // Continue with rest after ellipsis
            ast_node_t *rest = instantiate_template_r(env, macro, ast_cdr(cdr),
                                                       bindings, ellipsis_index,
                                                       renames, error);
            if (*error) return NULL;

            // Append expanded to rest
            if (ast_is_nil(expanded)) {
                return rest;
            }
            ast_node_t *last = expanded;
            while (ast_is_pair(ast_cdr(last))) {
                last = ast_cdr(last);
            }
            last->value.pair.cdr = rest;
            return expanded;
        }

        // Regular pair
        ast_node_t *new_car = instantiate_template_r(env, macro, car, bindings,
                                                      ellipsis_index, renames, error);
        if (*error) return NULL;
        ast_node_t *new_cdr = instantiate_template_r(env, macro, cdr, bindings,
                                                      ellipsis_index, renames, error);
        if (*error) return NULL;
        return ast_pair(new_car, new_cdr);
    }

    // Other literals: return as-is
    return template;
}

// Wrapper that creates the rename map
static ast_node_t *instantiate_template(macro_env_t *env, macro_def_t *macro,
                                         ast_node_t *template, bindings_t *bindings,
                                         size_t ellipsis_index, char **error) {
    rename_map_t *renames = rename_map_create();
    ast_node_t *result = instantiate_template_r(env, macro, template, bindings,
                                                 ellipsis_index, renames, error);
    rename_map_free(renames);
    return result;
}

//==============================================================================
// Macro Definition and Environment
//==============================================================================

macro_env_t *macro_env_create(void) {
    macro_env_t *env = xmalloc(sizeof(macro_env_t));
    env->capacity = 16;
    env->macros = xmalloc(env->capacity * sizeof(macro_def_t));
    return env;
}

void macro_env_free(macro_env_t *env) {
    for (size_t i = 0; i < env->count; i++) {
        free(env->macros[i].name);
        for (size_t j = 0; j < env->macros[i].num_literals; j++) {
            free(env->macros[i].literals[j]);
        }
        free(env->macros[i].literals);
        free(env->macros[i].rules);
    }
    free(env->macros);
    free(env);
}

int macro_env_define(macro_env_t *env, const char *name, macro_def_t *macro) {
    // Check if already defined (replace)
    for (size_t i = 0; i < env->count; i++) {
        if (strcmp(env->macros[i].name, name) == 0) {
            // Free old definition
            free(env->macros[i].name);
            for (size_t j = 0; j < env->macros[i].num_literals; j++) {
                free(env->macros[i].literals[j]);
            }
            free(env->macros[i].literals);
            free(env->macros[i].rules);
            // Replace
            env->macros[i] = *macro;
            env->macros[i].name = xstrdup(name);
            return 0;
        }
    }

    // Add new
    if (env->count >= env->capacity) {
        env->capacity *= 2;
        env->macros = xrealloc(env->macros, env->capacity * sizeof(macro_def_t));
    }
    env->macros[env->count] = *macro;
    env->macros[env->count].name = xstrdup(name);
    env->count++;
    return 0;
}

macro_def_t *macro_env_lookup(macro_env_t *env, const char *name) {
    for (size_t i = 0; i < env->count; i++) {
        if (strcmp(env->macros[i].name, name) == 0) {
            return &env->macros[i];
        }
    }
    return NULL;
}

//==============================================================================
// Parsing define-syntax
//==============================================================================

int is_define_syntax(ast_node_t *form) {
    if (!ast_is_pair(form)) return 0;
    ast_node_t *head = ast_car(form);
    if (!ast_is_symbol(head)) return 0;
    return strcmp(symbol_name(head), "define-syntax") == 0;
}

// Parse: (define-syntax name (syntax-rules (literals...) rules...))
int macro_parse_define_syntax(macro_env_t *env, ast_node_t *form, char **error) {
    ast_node_t *rest = ast_cdr(form);

    // Get name
    if (!ast_is_pair(rest) || !ast_is_symbol(ast_car(rest))) {
        *error = format_error(form, "define-syntax: expected macro name");
        return -1;
    }
    const char *name = symbol_name(ast_car(rest));
    rest = ast_cdr(rest);

    // Get syntax-rules form
    if (!ast_is_pair(rest)) {
        *error = format_error(form, "define-syntax: expected syntax-rules");
        return -1;
    }
    ast_node_t *syntax_rules = ast_car(rest);

    if (!ast_is_pair(syntax_rules)) {
        *error = format_error(syntax_rules, "define-syntax: expected (syntax-rules ...)");
        return -1;
    }

    ast_node_t *sr_head = ast_car(syntax_rules);
    if (!ast_is_symbol(sr_head) || strcmp(symbol_name(sr_head), "syntax-rules") != 0) {
        *error = format_error(syntax_rules, "define-syntax: expected syntax-rules");
        return -1;
    }

    ast_node_t *sr_rest = ast_cdr(syntax_rules);

    // Get literals list
    if (!ast_is_pair(sr_rest)) {
        *error = format_error(syntax_rules, "syntax-rules: expected literals list");
        return -1;
    }
    ast_node_t *literals_list = ast_car(sr_rest);
    sr_rest = ast_cdr(sr_rest);

    // Parse literals
    size_t num_literals = 0;
    ast_node_t *lit = literals_list;
    while (ast_is_pair(lit)) {
        num_literals++;
        lit = ast_cdr(lit);
    }

    char **literals = xmalloc(num_literals * sizeof(char *));
    lit = literals_list;
    for (size_t i = 0; i < num_literals; i++) {
        if (!ast_is_symbol(ast_car(lit))) {
            *error = format_error(ast_car(lit), "syntax-rules: literals must be symbols");
            free(literals);
            return -1;
        }
        literals[i] = xstrdup(symbol_name(ast_car(lit)));
        lit = ast_cdr(lit);
    }

    // Parse rules
    size_t num_rules = 0;
    ast_node_t *r = sr_rest;
    while (ast_is_pair(r)) {
        num_rules++;
        r = ast_cdr(r);
    }

    syntax_rule_t *rules = xmalloc(num_rules * sizeof(syntax_rule_t));
    r = sr_rest;
    for (size_t i = 0; i < num_rules; i++) {
        ast_node_t *rule = ast_car(r);
        if (!ast_is_pair(rule) || !ast_is_pair(ast_cdr(rule))) {
            *error = format_error(rule, "syntax-rules: each rule must be (pattern template)");
            free(literals);
            free(rules);
            return -1;
        }
        rules[i].pattern = ast_car(rule);
        rules[i].template = ast_car(ast_cdr(rule));
        r = ast_cdr(r);
    }

    // Create and register macro
    macro_def_t macro = {0};
    macro.name = xstrdup(name);
    macro.literals = literals;
    macro.num_literals = num_literals;
    macro.rules = rules;
    macro.num_rules = num_rules;

    macro_env_define(env, name, &macro);
    return 0;
}

//==============================================================================
// Macro Expansion
//==============================================================================

// Forward declaration
static ast_node_t *expand_once(macro_env_t *env, ast_node_t *expr, int *changed, char **error);

// Expand macros recursively until no more expansions
ast_node_t *macro_expand(macro_env_t *env, ast_node_t *expr, char **error) {
    int changed = 1;
    int iterations = 0;
    const int max_iterations = 1000;  // Prevent infinite expansion

    while (changed && iterations < max_iterations) {
        changed = 0;
        expr = expand_once(env, expr, &changed, error);
        if (*error) return NULL;
        iterations++;
    }

    if (iterations >= max_iterations) {
        *error = format_error(expr, "macro expansion: exceeded maximum iterations (possible infinite loop)");
        return NULL;
    }

    return expr;
}

// Expand one level of macros
static ast_node_t *expand_once(macro_env_t *env, ast_node_t *expr, int *changed, char **error) {
    // Not a pair: no expansion needed
    if (!ast_is_pair(expr)) {
        return expr;
    }

    ast_node_t *head = ast_car(expr);

    // Check for special forms that shouldn't have their head expanded
    if (ast_is_symbol(head)) {
        const char *name = symbol_name(head);

        // quote: don't expand inside
        if (strcmp(name, "quote") == 0) {
            return expr;
        }

        // define-syntax: skip (handled separately)
        if (strcmp(name, "define-syntax") == 0) {
            return expr;
        }

        // Check if it's a macro call
        macro_def_t *macro = macro_env_lookup(env, name);
        if (macro) {
            // Try each rule
            for (size_t i = 0; i < macro->num_rules; i++) {
                bindings_t *bindings = bindings_create();
                // Pattern's car is the macro keyword (ignored), match cdr against expr's cdr
                ast_node_t *pattern_args = ast_cdr(macro->rules[i].pattern);
                ast_node_t *input_args = ast_cdr(expr);

                if (pattern_match(macro, pattern_args, input_args, bindings)) {
                    // Match found! Instantiate template
                    ast_node_t *result = instantiate_template(env, macro,
                                                               macro->rules[i].template,
                                                               bindings, 0, error);
                    bindings_free(bindings);
                    if (*error) return NULL;
                    *changed = 1;
                    return result;
                }
                bindings_free(bindings);
            }
            // No rule matched - error
            char buf[256];
            snprintf(buf, sizeof(buf), "macro %s: no matching rule", name);
            *error = format_error(expr, buf);
            return NULL;
        }
    }

    // Not a macro call - recursively expand subexpressions
    ast_node_t *new_car = expand_once(env, head, changed, error);
    if (*error) return NULL;
    ast_node_t *new_cdr = expand_once(env, ast_cdr(expr), changed, error);
    if (*error) return NULL;

    if (new_car != head || new_cdr != ast_cdr(expr)) {
        return ast_pair(new_car, new_cdr);
    }
    return expr;
}

// Expand top-level forms, handling define-syntax specially
ast_node_t **macro_expand_toplevel(macro_env_t *env, ast_node_t **forms,
                                    size_t count, size_t *out_count, char **error) {
    // First pass: register all macros
    for (size_t i = 0; i < count; i++) {
        if (is_define_syntax(forms[i])) {
            if (macro_parse_define_syntax(env, forms[i], error) < 0) {
                return NULL;
            }
        }
    }

    // Second pass: expand macros in non-define-syntax forms
    size_t capacity = count;
    ast_node_t **result = xmalloc(capacity * sizeof(ast_node_t *));
    size_t result_count = 0;

    for (size_t i = 0; i < count; i++) {
        if (is_define_syntax(forms[i])) {
            // Skip define-syntax forms (already processed)
            continue;
        }

        if (is_define_library(forms[i])) {
            // Skip define-library forms (handled separately)
            continue;
        }

        ast_node_t *expanded = macro_expand(env, forms[i], error);
        if (*error) {
            free(result);
            return NULL;
        }

        if (result_count >= capacity) {
            capacity *= 2;
            result = xrealloc(result, capacity * sizeof(ast_node_t *));
        }
        result[result_count++] = expanded;
    }

    *out_count = result_count;
    return result;
}
