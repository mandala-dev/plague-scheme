#ifndef PSCM_LIBRARY_H
#define PSCM_LIBRARY_H

#include "parser.h"
#include "macros.h"

/*
 * R7RS Library System
 *
 * Implements (define-library ...) form for modular Scheme programs.
 *
 * Syntax:
 *   (define-library (library-name ...)
 *     (export export-spec ...)
 *     (import import-set ...)
 *     (begin command-or-definition ...)
 *     (include filename ...)
 *     (cond-expand clause ...))
 *
 * Example:
 *   (define-library (mylib utils)
 *     (export helper square)
 *     (import (scheme base))
 *     (begin
 *       (define (helper x) (* x 2))
 *       (define (square x) (* x x))))
 */

// Forward declarations
typedef struct library library_t;
typedef struct library_registry library_registry_t;
typedef struct export_spec export_spec_t;
typedef struct import_spec import_spec_t;

// Export specification: id or (rename internal external)
struct export_spec {
    char *internal_name;    // Name inside library
    char *external_name;    // Name exported (same if not renamed)
    struct export_spec *next;
};

// Import specification: library reference with optional modifiers
struct import_spec {
    char **lib_name;        // Library name parts (e.g., "scheme", "base")
    size_t lib_name_len;
    // Import modifiers (for future: only, except, prefix, rename)
    struct import_spec *next;
};

// A library definition
struct library {
    char **name;            // Library name parts
    size_t name_len;
    export_spec_t *exports; // Exported identifiers
    import_spec_t *imports; // Imported libraries
    ast_node_t **body;      // Body expressions (from begin clauses)
    size_t body_count;
    char *source_file;      // Source file path (for error messages)
    int is_loaded;          // Has this library been fully processed?
};

// Library registry
struct library_registry {
    library_t **libraries;
    size_t count;
    size_t capacity;
    char **search_paths;    // Directories to search for library files
    size_t num_paths;
};

// Create/destroy library registry
library_registry_t *library_registry_create(void);
void library_registry_free(library_registry_t *reg);

// Add a search path for library files
void library_registry_add_path(library_registry_t *reg, const char *path);

// Check if a form is a define-library form
int is_define_library(ast_node_t *form);

// Parse a define-library form
// Returns the library or NULL on error
library_t *library_parse(ast_node_t *form, const char *source_file, char **error);

// Register a library in the registry
// Returns 0 on success, -1 if library with same name exists
int library_registry_add(library_registry_t *reg, library_t *lib);

// Look up a library by name
// Returns NULL if not found
library_t *library_registry_lookup(library_registry_t *reg, char **name, size_t name_len);

// Load a library from file (searches search paths)
// Returns the library or NULL if not found/error
library_t *library_registry_load(library_registry_t *reg, char **name, size_t name_len, char **error);

// Resolve all imports for a library
// Loads and processes dependent libraries recursively
// Returns 0 on success, -1 on error
int library_resolve_imports(library_registry_t *reg, library_t *lib,
                           macro_env_t *macro_env, char **error);

// Get the combined body of a library after resolving imports
// This includes imported definitions made visible
// Returns array of expressions, sets *count
ast_node_t **library_get_expanded_body(library_registry_t *reg, library_t *lib,
                                        macro_env_t *macro_env, size_t *count, char **error);

// Free a library
void library_free(library_t *lib);

// Convert library name to string (for error messages)
// Returns allocated string that must be freed
char *library_name_to_string(char **name, size_t len);

// Standard R7RS libraries
// Returns 1 if name refers to a built-in library
int is_builtin_library(char **name, size_t len);

// Get built-in library exports
// Returns list of exported identifiers for a built-in library
const char **get_builtin_exports(char **name, size_t len, size_t *count);

#endif // PSCM_LIBRARY_H
