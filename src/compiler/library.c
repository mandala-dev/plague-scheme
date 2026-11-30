#include "library.h"
#include "memory.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// List of R7RS (scheme base) exports
static const char *scheme_base_exports[] = {
    // Binding constructs
    "define", "define-syntax", "let", "let*", "letrec", "letrec*",
    "let-values", "let*-values", "lambda", "set!",
    // Control flow
    "if", "cond", "case", "and", "or", "when", "unless",
    "begin", "do",
    // Procedures
    "apply", "call/cc", "call-with-current-continuation",
    "call-with-values", "values", "dynamic-wind",
    // Boolean
    "not", "boolean?", "boolean=?",
    // Equivalence
    "eq?", "eqv?", "equal?",
    // Pairs and lists
    "pair?", "cons", "car", "cdr", "set-car!", "set-cdr!",
    "caar", "cadr", "cdar", "cddr",
    "null?", "list?", "make-list", "list", "length",
    "append", "reverse", "list-tail", "list-ref", "list-set!",
    "memq", "memv", "member", "assq", "assv", "assoc",
    "list-copy",
    // Symbols
    "symbol?", "symbol=?", "symbol->string", "string->symbol",
    // Numbers
    "number?", "complex?", "real?", "rational?", "integer?",
    "exact?", "inexact?", "exact-integer?",
    "=", "<", ">", "<=", ">=",
    "zero?", "positive?", "negative?", "odd?", "even?",
    "max", "min", "+", "*", "-", "/",
    "abs", "floor/", "floor-quotient", "floor-remainder",
    "truncate/", "truncate-quotient", "truncate-remainder",
    "quotient", "remainder", "modulo",
    "gcd", "lcm", "numerator", "denominator",
    "floor", "ceiling", "truncate", "round",
    "rationalize", "square", "sqrt", "exact-integer-sqrt",
    "expt",
    "number->string", "string->number",
    // Characters
    "char?", "char=?", "char<?", "char>?", "char<=?", "char>=?",
    "char->integer", "integer->char",
    // Strings
    "string?", "make-string", "string", "string-length",
    "string-ref", "string-set!",
    "string=?", "string<?", "string>?", "string<=?", "string>=?",
    "substring", "string-append", "string->list", "list->string",
    "string-copy", "string-copy!", "string-fill!",
    // Vectors
    "vector?", "make-vector", "vector", "vector-length",
    "vector-ref", "vector-set!",
    "vector->list", "list->vector",
    "vector->string", "string->vector",
    "vector-copy", "vector-copy!", "vector-fill!",
    // Bytevectors
    "bytevector?", "make-bytevector", "bytevector",
    "bytevector-length", "bytevector-u8-ref", "bytevector-u8-set!",
    "bytevector-copy", "bytevector-copy!", "bytevector-append",
    "utf8->string", "string->utf8",
    // Control features
    "procedure?", "map", "for-each",
    "string-map", "string-for-each",
    "vector-map", "vector-for-each",
    // Exceptions
    "error", "error-object?", "error-object-message",
    "error-object-irritants", "read-error?", "file-error?",
    "raise", "raise-continuable", "with-exception-handler", "guard",
    // Input/Output
    "input-port?", "output-port?", "textual-port?", "binary-port?",
    "port?", "input-port-open?", "output-port-open?",
    "current-input-port", "current-output-port", "current-error-port",
    "close-port", "close-input-port", "close-output-port",
    "open-input-string", "open-output-string", "get-output-string",
    "read-char", "peek-char", "read-line", "eof-object?", "eof-object",
    "char-ready?",
    "newline", "write-char", "write-string",
    // System
    "features",
    // Quoting
    "quote", "quasiquote", "unquote", "unquote-splicing",
    NULL
};

static const char *scheme_write_exports[] = {
    "write", "write-shared", "write-simple", "display",
    NULL
};

static const char *scheme_read_exports[] = {
    "read",
    NULL
};

static const char *scheme_cxr_exports[] = {
    "caaar", "caadr", "cadar", "caddr",
    "cdaar", "cdadr", "cddar", "cdddr",
    "caaaar", "caaadr", "caadar", "caaddr",
    "cadaar", "cadadr", "caddar", "cadddr",
    "cdaaar", "cdaadr", "cdadar", "cdaddr",
    "cddaar", "cddadr", "cdddar", "cddddr",
    NULL
};

static const char *scheme_char_exports[] = {
    "char-alphabetic?", "char-numeric?", "char-whitespace?",
    "char-upper-case?", "char-lower-case?",
    "digit-value", "char-upcase", "char-downcase", "char-foldcase",
    "char-ci=?", "char-ci<?", "char-ci>?", "char-ci<=?", "char-ci>=?",
    "string-ci=?", "string-ci<?", "string-ci>?", "string-ci<=?", "string-ci>=?",
    "string-upcase", "string-downcase", "string-foldcase",
    NULL
};

// Library registry functions
library_registry_t *library_registry_create(void) {
    library_registry_t *reg = compiler_zalloc(sizeof(library_registry_t));
    reg->capacity = 16;
    reg->libraries = compiler_zalloc(reg->capacity * sizeof(library_t *));
    reg->count = 0;
    reg->search_paths = NULL;
    reg->num_paths = 0;
    return reg;
}

void library_registry_free(library_registry_t *reg) {
    if (!reg) return;
    for (size_t i = 0; i < reg->count; i++) {
        library_free(reg->libraries[i]);
    }
    free(reg->libraries);
    for (size_t i = 0; i < reg->num_paths; i++) {
        free(reg->search_paths[i]);
    }
    free(reg->search_paths);
    free(reg);
}

void library_registry_add_path(library_registry_t *reg, const char *path) {
    reg->num_paths++;
    reg->search_paths = realloc(reg->search_paths, reg->num_paths * sizeof(char *));
    reg->search_paths[reg->num_paths - 1] = compiler_strdup(path);
}

// Check if a form is (define-library ...)
int is_define_library(ast_node_t *form) {
    if (!ast_is_pair(form)) return 0;
    ast_node_t *head = ast_car(form);
    if (!ast_is_symbol(head)) return 0;
    return strcmp(symbol_name(head), "define-library") == 0;
}

// Parse library name: (name part1 part2 ...)
static int parse_library_name(ast_node_t *name_list, char ***out_name, size_t *out_len, char **error) {
    if (!ast_is_pair(name_list)) {
        *error = compiler_strdup("library name must be a list");
        return -1;
    }

    // Count parts
    size_t count = ast_list_length(name_list);
    if (count == 0) {
        *error = compiler_strdup("library name cannot be empty");
        return -1;
    }

    char **name = compiler_zalloc(count * sizeof(char *));
    size_t idx = 0;

    ast_node_t *curr = name_list;
    while (ast_is_pair(curr)) {
        ast_node_t *part = ast_car(curr);
        if (ast_is_symbol(part)) {
            name[idx++] = compiler_strdup(symbol_name(part));
        } else if (part->type == AST_FIXNUM) {
            // Version numbers are allowed in library names
            char buf[32];
            snprintf(buf, sizeof(buf), "%lld", (long long)part->value.fixnum);
            name[idx++] = compiler_strdup(buf);
        } else {
            for (size_t i = 0; i < idx; i++) free(name[i]);
            free(name);
            *error = compiler_strdup("library name parts must be symbols or integers");
            return -1;
        }
        curr = ast_cdr(curr);
    }

    *out_name = name;
    *out_len = count;
    return 0;
}

// Parse export clause: (export spec ...)
static int parse_exports(ast_node_t *clause, export_spec_t **exports, char **error) {
    ast_node_t *curr = ast_cdr(clause);  // Skip 'export'

    while (ast_is_pair(curr)) {
        ast_node_t *spec = ast_car(curr);
        export_spec_t *exp = compiler_zalloc(sizeof(export_spec_t));

        if (ast_is_symbol(spec)) {
            // Simple export: id
            exp->internal_name = compiler_strdup(symbol_name(spec));
            exp->external_name = compiler_strdup(symbol_name(spec));
        } else if (ast_is_pair(spec)) {
            // Rename export: (rename internal external)
            ast_node_t *head = ast_car(spec);
            if (!ast_is_symbol(head) || strcmp(symbol_name(head), "rename") != 0) {
                free(exp);
                *error = compiler_strdup("invalid export spec");
                return -1;
            }
            ast_node_t *rest = ast_cdr(spec);
            if (!ast_is_pair(rest) || !ast_is_symbol(ast_car(rest))) {
                free(exp);
                *error = compiler_strdup("rename export requires internal name");
                return -1;
            }
            exp->internal_name = compiler_strdup(symbol_name(ast_car(rest)));
            rest = ast_cdr(rest);
            if (!ast_is_pair(rest) || !ast_is_symbol(ast_car(rest))) {
                free(exp->internal_name);
                free(exp);
                *error = compiler_strdup("rename export requires external name");
                return -1;
            }
            exp->external_name = compiler_strdup(symbol_name(ast_car(rest)));
        } else {
            free(exp);
            *error = compiler_strdup("invalid export spec");
            return -1;
        }

        exp->next = *exports;
        *exports = exp;
        curr = ast_cdr(curr);
    }

    return 0;
}

// Parse import clause: (import import-set ...)
static int parse_imports(ast_node_t *clause, import_spec_t **imports, char **error) {
    ast_node_t *curr = ast_cdr(clause);  // Skip 'import'

    while (ast_is_pair(curr)) {
        ast_node_t *set = ast_car(curr);
        import_spec_t *imp = compiler_zalloc(sizeof(import_spec_t));

        if (parse_library_name(set, &imp->lib_name, &imp->lib_name_len, error) < 0) {
            free(imp);
            return -1;
        }

        imp->next = *imports;
        *imports = imp;
        curr = ast_cdr(curr);
    }

    return 0;
}

// Parse a define-library form
library_t *library_parse(ast_node_t *form, const char *source_file, char **error) {
    if (!is_define_library(form)) {
        *error = compiler_strdup("not a define-library form");
        return NULL;
    }

    ast_node_t *rest = ast_cdr(form);  // Skip 'define-library'
    if (!ast_is_pair(rest)) {
        *error = compiler_strdup("define-library requires a library name");
        return NULL;
    }

    library_t *lib = compiler_zalloc(sizeof(library_t));
    lib->source_file = source_file ? compiler_strdup(source_file) : NULL;
    lib->exports = NULL;
    lib->imports = NULL;
    lib->body = NULL;
    lib->body_count = 0;
    lib->is_loaded = 0;

    // Parse library name
    if (parse_library_name(ast_car(rest), &lib->name, &lib->name_len, error) < 0) {
        library_free(lib);
        return NULL;
    }

    // Parse library declarations
    size_t body_capacity = 16;
    lib->body = compiler_zalloc(body_capacity * sizeof(ast_node_t *));

    rest = ast_cdr(rest);
    while (ast_is_pair(rest)) {
        ast_node_t *decl = ast_car(rest);

        if (!ast_is_pair(decl)) {
            *error = compiler_strdup("library declaration must be a list");
            library_free(lib);
            return NULL;
        }

        ast_node_t *head = ast_car(decl);
        if (!ast_is_symbol(head)) {
            *error = compiler_strdup("library declaration must start with a symbol");
            library_free(lib);
            return NULL;
        }

        const char *keyword = symbol_name(head);

        if (strcmp(keyword, "export") == 0) {
            if (parse_exports(decl, &lib->exports, error) < 0) {
                library_free(lib);
                return NULL;
            }
        } else if (strcmp(keyword, "import") == 0) {
            if (parse_imports(decl, &lib->imports, error) < 0) {
                library_free(lib);
                return NULL;
            }
        } else if (strcmp(keyword, "begin") == 0) {
            // Add body expressions
            ast_node_t *body = ast_cdr(decl);
            while (ast_is_pair(body)) {
                if (lib->body_count >= body_capacity) {
                    body_capacity *= 2;
                    lib->body = realloc(lib->body, body_capacity * sizeof(ast_node_t *));
                }
                lib->body[lib->body_count++] = ast_car(body);
                body = ast_cdr(body);
            }
        } else if (strcmp(keyword, "include") == 0) {
            // TODO: implement include
            *error = compiler_strdup("include not yet implemented");
            library_free(lib);
            return NULL;
        } else if (strcmp(keyword, "include-ci") == 0) {
            *error = compiler_strdup("include-ci not yet implemented");
            library_free(lib);
            return NULL;
        } else if (strcmp(keyword, "cond-expand") == 0) {
            // TODO: implement cond-expand
            *error = compiler_strdup("cond-expand not yet implemented");
            library_free(lib);
            return NULL;
        } else {
            char buf[256];
            snprintf(buf, sizeof(buf), "unknown library declaration: %s", keyword);
            *error = compiler_strdup(buf);
            library_free(lib);
            return NULL;
        }

        rest = ast_cdr(rest);
    }

    return lib;
}

// Compare library names
static int library_name_equal(char **a, size_t a_len, char **b, size_t b_len) {
    if (a_len != b_len) return 0;
    for (size_t i = 0; i < a_len; i++) {
        if (strcmp(a[i], b[i]) != 0) return 0;
    }
    return 1;
}

int library_registry_add(library_registry_t *reg, library_t *lib) {
    // Check for duplicate
    if (library_registry_lookup(reg, lib->name, lib->name_len)) {
        return -1;
    }

    if (reg->count >= reg->capacity) {
        reg->capacity *= 2;
        reg->libraries = realloc(reg->libraries, reg->capacity * sizeof(library_t *));
    }

    reg->libraries[reg->count++] = lib;
    return 0;
}

library_t *library_registry_lookup(library_registry_t *reg, char **name, size_t name_len) {
    for (size_t i = 0; i < reg->count; i++) {
        library_t *lib = reg->libraries[i];
        if (library_name_equal(lib->name, lib->name_len, name, name_len)) {
            return lib;
        }
    }
    return NULL;
}

// Convert library name to file path
static char *library_name_to_path(char **name, size_t len) {
    // Calculate total length
    size_t total = 0;
    for (size_t i = 0; i < len; i++) {
        total += strlen(name[i]) + 1;  // +1 for / or .sld
    }
    total += 4;  // .sld extension

    char *path = compiler_zalloc(total + 1);
    path[0] = '\0';

    for (size_t i = 0; i < len; i++) {
        strcat(path, name[i]);
        if (i < len - 1) {
            strcat(path, "/");
        }
    }
    strcat(path, ".sld");

    return path;
}

library_t *library_registry_load(library_registry_t *reg, char **name, size_t name_len, char **error) {
    // First check if already loaded
    library_t *existing = library_registry_lookup(reg, name, name_len);
    if (existing) return existing;

    // Check if it's a built-in library
    if (is_builtin_library(name, name_len)) {
        // Create a placeholder library for built-ins
        library_t *lib = compiler_zalloc(sizeof(library_t));
        lib->name = compiler_zalloc(name_len * sizeof(char *));
        for (size_t i = 0; i < name_len; i++) {
            lib->name[i] = compiler_strdup(name[i]);
        }
        lib->name_len = name_len;
        lib->exports = NULL;
        lib->imports = NULL;
        lib->body = NULL;
        lib->body_count = 0;
        lib->source_file = NULL;
        lib->is_loaded = 1;  // Built-ins are always "loaded"

        // Add exports
        size_t export_count;
        const char **exports = get_builtin_exports(name, name_len, &export_count);
        for (size_t i = 0; i < export_count; i++) {
            export_spec_t *exp = compiler_zalloc(sizeof(export_spec_t));
            exp->internal_name = compiler_strdup(exports[i]);
            exp->external_name = compiler_strdup(exports[i]);
            exp->next = lib->exports;
            lib->exports = exp;
        }

        library_registry_add(reg, lib);
        return lib;
    }

    // Try to find the library file
    char *rel_path = library_name_to_path(name, name_len);
    char *full_path = NULL;
    FILE *f = NULL;

    // Search in search paths
    for (size_t i = 0; i < reg->num_paths; i++) {
        size_t len = strlen(reg->search_paths[i]) + 1 + strlen(rel_path) + 1;
        full_path = compiler_zalloc(len);
        snprintf(full_path, len, "%s/%s", reg->search_paths[i], rel_path);

        f = fopen(full_path, "r");
        if (f) break;

        free(full_path);
        full_path = NULL;
    }

    free(rel_path);

    if (!f) {
        char *name_str = library_name_to_string(name, name_len);
        char buf[512];
        snprintf(buf, sizeof(buf), "library not found: %s", name_str);
        free(name_str);
        *error = compiler_strdup(buf);
        return NULL;
    }

    // Read file contents
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);

    char *source = compiler_zalloc(size + 1);
    size_t read = fread(source, 1, size, f);
    source[read] = '\0';
    fclose(f);

    // Parse the file
    parser_t parser;
    parser_init(&parser, source, full_path);

    ast_node_t *form = parser_parse(&parser);
    if (parser.had_error) {
        *error = compiler_strdup(parser.error_message);
        free(source);
        free(full_path);
        return NULL;
    }

    if (!is_define_library(form)) {
        *error = compiler_strdup("library file does not contain define-library");
        ast_free(form);
        free(source);
        free(full_path);
        return NULL;
    }

    library_t *lib = library_parse(form, full_path, error);
    free(source);
    free(full_path);

    if (!lib) {
        ast_free(form);
        return NULL;
    }

    // Note: we don't free the AST because the library body references it

    library_registry_add(reg, lib);
    return lib;
}

int library_resolve_imports(library_registry_t *reg, library_t *lib,
                           macro_env_t *macro_env, char **error) {
    if (lib->is_loaded) return 0;

    // Load all imported libraries
    import_spec_t *imp = lib->imports;
    while (imp) {
        library_t *imported = library_registry_load(reg, imp->lib_name, imp->lib_name_len, error);
        if (!imported) return -1;

        // Recursively resolve imports
        if (library_resolve_imports(reg, imported, macro_env, error) < 0) {
            return -1;
        }

        imp = imp->next;
    }

    lib->is_loaded = 1;
    return 0;
}

ast_node_t **library_get_expanded_body(library_registry_t *reg, library_t *lib,
                                        macro_env_t *macro_env, size_t *count, char **error) {
    // First resolve imports
    if (library_resolve_imports(reg, lib, macro_env, error) < 0) {
        return NULL;
    }

    // For now, just return the library body directly
    // In a full implementation, we would also include imported bindings
    *count = lib->body_count;
    return lib->body;
}

void library_free(library_t *lib) {
    if (!lib) return;

    for (size_t i = 0; i < lib->name_len; i++) {
        free(lib->name[i]);
    }
    free(lib->name);

    export_spec_t *exp = lib->exports;
    while (exp) {
        export_spec_t *next = exp->next;
        free(exp->internal_name);
        free(exp->external_name);
        free(exp);
        exp = next;
    }

    import_spec_t *imp = lib->imports;
    while (imp) {
        import_spec_t *next = imp->next;
        for (size_t i = 0; i < imp->lib_name_len; i++) {
            free(imp->lib_name[i]);
        }
        free(imp->lib_name);
        free(imp);
        imp = next;
    }

    free(lib->body);
    free(lib->source_file);
    free(lib);
}

char *library_name_to_string(char **name, size_t len) {
    // Calculate size
    size_t total = 2;  // ()
    for (size_t i = 0; i < len; i++) {
        total += strlen(name[i]);
        if (i < len - 1) total += 1;  // space
    }

    char *str = compiler_zalloc(total + 1);
    str[0] = '(';
    str[1] = '\0';

    for (size_t i = 0; i < len; i++) {
        strcat(str, name[i]);
        if (i < len - 1) strcat(str, " ");
    }
    strcat(str, ")");

    return str;
}

static const char *scheme_hash_table_exports[] = {
    "make-hash-table", "hash-table?", "hash-table-ref/default",
    "hash-table-contains?", "hash-table-set!", "hash-table-delete!", NULL
};

static const char *scheme_comparator_exports[] = {
    "make-comparator", "string-hash", NULL
};

int is_builtin_library(char **name, size_t len) {
    if (len < 1) return 0;
    if (strcmp(name[0], "scheme") != 0) return 0;
    if (len != 2) return 0;

    const char *second = name[1];
    return strcmp(second, "base") == 0 ||
           strcmp(second, "hash-table") == 0 ||
           strcmp(second, "comparator") == 0 ||
           strcmp(second, "write") == 0 ||
           strcmp(second, "read") == 0 ||
           strcmp(second, "cxr") == 0 ||
           strcmp(second, "char") == 0 ||
           strcmp(second, "case-lambda") == 0 ||
           strcmp(second, "complex") == 0 ||
           strcmp(second, "eval") == 0 ||
           strcmp(second, "file") == 0 ||
           strcmp(second, "inexact") == 0 ||
           strcmp(second, "lazy") == 0 ||
           strcmp(second, "load") == 0 ||
           strcmp(second, "process-context") == 0 ||
           strcmp(second, "r5rs") == 0 ||
           strcmp(second, "repl") == 0 ||
           strcmp(second, "time") == 0;
}

const char **get_builtin_exports(char **name, size_t len, size_t *count) {
    *count = 0;
    if (len != 2 || strcmp(name[0], "scheme") != 0) {
        return NULL;
    }

    const char **exports = NULL;
    const char *second = name[1];

    if (strcmp(second, "base") == 0) {
        exports = scheme_base_exports;
    } else if (strcmp(second, "hash-table") == 0) {
        exports = scheme_hash_table_exports;
    } else if (strcmp(second, "comparator") == 0) {
        exports = scheme_comparator_exports;
    } else if (strcmp(second, "write") == 0) {
        exports = scheme_write_exports;
    } else if (strcmp(second, "read") == 0) {
        exports = scheme_read_exports;
    } else if (strcmp(second, "cxr") == 0) {
        exports = scheme_cxr_exports;
    } else if (strcmp(second, "char") == 0) {
        exports = scheme_char_exports;
    } else {
        // Return empty for unimplemented libraries
        return NULL;
    }

    // Count exports
    if (exports) {
        while (exports[*count] != NULL) {
            (*count)++;
        }
    }

    return exports;
}
