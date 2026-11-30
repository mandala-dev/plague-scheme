#ifndef PSCM_MACROS_H
#define PSCM_MACROS_H

#include "parser.h"

/*
 * R7RS-small Macro System
 *
 * Implements hygienic macros via syntax-rules pattern matching.
 *
 * Key concepts:
 * - Pattern variables: Identifiers in patterns that match and bind to syntax
 * - Ellipsis (...): Matches zero or more of the preceding pattern
 * - Literals: Symbols that must match literally (not as pattern variables)
 * - Hygiene: Introduced identifiers are renamed to avoid capture
 *
 * Example:
 *   (define-syntax when
 *     (syntax-rules ()
 *       ((when test expr ...)
 *        (if test (begin expr ...)))))
 */

// Forward declarations
typedef struct macro_env macro_env_t;
typedef struct syntax_rule syntax_rule_t;
typedef struct macro_def macro_def_t;

// A single syntax-rules clause: (pattern template)
struct syntax_rule {
    ast_node_t *pattern;    // Pattern to match (first element is keyword, ignored)
    ast_node_t *template;   // Template for expansion
};

// A macro definition (from define-syntax with syntax-rules)
struct macro_def {
    char *name;                 // Macro name
    char **literals;            // Literal symbols (not pattern variables)
    size_t num_literals;
    syntax_rule_t *rules;       // Array of syntax rules
    size_t num_rules;
    int hygiene_counter;        // For generating unique renamed symbols
};

// Macro environment (stores macro definitions)
struct macro_env {
    macro_def_t *macros;
    size_t count;
    size_t capacity;
    int global_hygiene_counter; // Global counter for hygiene
};

// Create/destroy macro environment
macro_env_t *macro_env_create(void);
void macro_env_free(macro_env_t *env);

// Register a macro definition
// Returns 0 on success, -1 on error
int macro_env_define(macro_env_t *env, const char *name, macro_def_t *macro);

// Look up a macro by name
// Returns NULL if not found
macro_def_t *macro_env_lookup(macro_env_t *env, const char *name);

// Parse a define-syntax form and register the macro
// (define-syntax name (syntax-rules (literals...) rules...))
// Returns 0 on success, -1 on error
int macro_parse_define_syntax(macro_env_t *env, ast_node_t *form, char **error);

// Expand all macros in an expression
// Returns the expanded expression (may be the same if no macros)
// Sets *error on failure
ast_node_t *macro_expand(macro_env_t *env, ast_node_t *expr, char **error);

// Expand macros in a list of top-level forms
// Handles define-syntax forms specially (registers them, doesn't include in output)
// Returns new array of expanded forms, sets *out_count
ast_node_t **macro_expand_toplevel(macro_env_t *env, ast_node_t **forms,
                                    size_t count, size_t *out_count, char **error);

// Check if a form is a define-syntax form
int is_define_syntax(ast_node_t *form);

#endif // PSCM_MACROS_H
