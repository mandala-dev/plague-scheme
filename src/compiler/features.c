#include "features.h"
#include "runtime/feature_ids.h"
#include <string.h>

static int requirement(ast_node_t *r, library_available_fn available, void *context, const char **error) {
    if (ast_is_symbol(r)) {
        for(size_t i=0;i<sizeof(pscm_features)/sizeof(*pscm_features);i++)
            if (ast_symbol_named(r,pscm_features[i])) return 1;
        return 0;
    }
    if (!ast_is_pair(r)) { *error = "invalid feature requirement"; return 0; }
    ast_node_t *head = ast_car(r), *args = ast_cdr(r);
    if (ast_symbol_named(head, "not") || ast_symbol_named(head, "library")) {
        if (!ast_is_pair(args) || !ast_is_nil(ast_cdr(args))) { *error = "expected one feature operand"; return 0; }
        if (ast_symbol_named(head, "not")) return !requirement(ast_car(args), available, context, error);
        ast_node_t *name = ast_car(args);
        if (!ast_is_pair(name)) { *error = "expected library name"; return 0; }
        return available(context, name);
    }
    int all = ast_symbol_named(head, "and");
    if (!all && !ast_symbol_named(head, "or")) { *error = "unknown feature operator"; return 0; }
    int matched = all;
    for (; ast_is_pair(args); args = ast_cdr(args)) {
        if (matched == all) matched = requirement(ast_car(args), available, context, error);
        if (*error) return 0;
    }
    if (!ast_is_nil(args)) *error = "improper feature requirement";
    return matched;
}

ast_node_t *select_features(ast_node_t *clauses, library_available_fn available, void *context,
                            const char **error) {
    ast_node_t *selected = NULL;
    *error = NULL;
    for (; ast_is_pair(clauses); clauses = ast_cdr(clauses)) {
        ast_node_t *clause = ast_car(clauses);
        if (!ast_is_pair(clause)) { *error = "empty cond-expand clause"; return NULL; }
        ast_node_t *test = ast_car(clause);
        int fallback = ast_symbol_named(test, "else");
        if (fallback && !ast_is_nil(ast_cdr(clauses))) { *error = "else must be the last cond-expand clause"; return NULL; }
        if (!selected && (fallback || requirement(test, available, context, error))) {
            selected = ast_cdr(clause);
            ast_node_t *p = selected;
            while (ast_is_pair(p)) p = ast_cdr(p);
            if (!ast_is_nil(p)) *error = "improper cond-expand clause";
        }
        if (*error) return NULL;
    }
    if (!ast_is_nil(clauses)) *error = "improper cond-expand clauses";
    return selected;
}
