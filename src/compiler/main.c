#include "lexer.h"
#include "parser.h"
#include "macros.h"
#include "codegen.h"
#include "library.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *read_file(const char *path) {
    FILE *file = fopen(path, "rb");
    if (!file) {
        fprintf(stderr, "Could not open file: %s\n", path);
        return NULL;
    }

    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    fseek(file, 0, SEEK_SET);

    char *buffer = malloc(size + 1);
    if (!buffer) {
        fprintf(stderr, "Out of memory\n");
        fclose(file);
        return NULL;
    }

    size_t read = fread(buffer, 1, size, file);
    buffer[read] = '\0';
    fclose(file);

    return buffer;
}

static void print_usage(const char *prog) {
    fprintf(stderr, "Usage: %s [options] <input.scm>\n", prog);
    fprintf(stderr, "Options:\n");
    fprintf(stderr, "  -o <file>    Output file (default: stdout)\n");
    fprintf(stderr, "  -L <dir>     Add library search path\n");
    fprintf(stderr, "  -t           Tokenize only (debug)\n");
    fprintf(stderr, "  -p           Parse only (debug)\n");
    fprintf(stderr, "  -h           Show this help\n");
}

int main(int argc, char **argv) {
    const char *input_file = NULL;
    const char *output_file = NULL;
    int tokenize_only = 0;
    int parse_only = 0;
    char **lib_paths = NULL;
    size_t num_lib_paths = 0;

    // Parse arguments
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-o") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "Missing argument for -o\n");
                return 1;
            }
            output_file = argv[++i];
        } else if (strcmp(argv[i], "-L") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "Missing argument for -L\n");
                return 1;
            }
            num_lib_paths++;
            lib_paths = realloc(lib_paths, num_lib_paths * sizeof(char *));
            lib_paths[num_lib_paths - 1] = argv[++i];
        } else if (strcmp(argv[i], "-t") == 0) {
            tokenize_only = 1;
        } else if (strcmp(argv[i], "-p") == 0) {
            parse_only = 1;
        } else if (strcmp(argv[i], "-h") == 0) {
            print_usage(argv[0]);
            free(lib_paths);
            return 0;
        } else if (argv[i][0] == '-') {
            fprintf(stderr, "Unknown option: %s\n", argv[i]);
            free(lib_paths);
            return 1;
        } else {
            input_file = argv[i];
        }
    }

    if (!input_file) {
        print_usage(argv[0]);
        free(lib_paths);
        return 1;
    }

    // Create library registry
    library_registry_t *lib_reg = library_registry_create();
    for (size_t i = 0; i < num_lib_paths; i++) {
        library_registry_add_path(lib_reg, lib_paths[i]);
    }
    // Add default library path (relative to input file)
    library_registry_add_path(lib_reg, ".");
    library_registry_add_path(lib_reg, "lib");
    free(lib_paths);

    // Read input file
    char *source = read_file(input_file);
    if (!source) {
        library_registry_free(lib_reg);
        return 1;
    }

    // Tokenize only mode
    if (tokenize_only) {
        lexer_t lex;
        lexer_init(&lex, source);

        token_t tok;
        do {
            tok = lexer_next(&lex);
            printf("%d:%d %s", tok.line, tok.column, token_type_name(tok.type));
            if (tok.type == TOK_SYMBOL || tok.type == TOK_STRING || tok.type == TOK_NUMBER_TEXT) {
                printf(" \"%.*s\"", (int)tok.length, tok.start);
            } else if (tok.type == TOK_NUMBER) {
                if (tok.is_float) {
                    printf(" %g", tok.value.flonum);
                } else if (tok.is_rational) {
                    printf(" %lld/%lld",(long long)tok.value.rational.numerator,(long long)tok.value.rational.denominator);
                } else {
                    printf(" %lld", (long long)tok.value.integer);
                }
            } else if (tok.type == TOK_BOOLEAN) {
                printf(" %s", tok.value.boolean ? "#t" : "#f");
            } else if (tok.type == TOK_ERROR) {
                printf(" %s", tok.start);
            }
            printf("\n");
        } while (tok.type != TOK_EOF && tok.type != TOK_ERROR);

        free(source);
        library_registry_free(lib_reg);
        return 0;
    }

    // Parse
    parser_t parser;
    parser_init(&parser, source, input_file);

    // Collect all expressions
    size_t capacity = 16;
    size_t count = 0;
    ast_node_t **exprs = malloc(capacity * sizeof(ast_node_t *));

    while (!parser.had_error) {
        ast_node_t *expr = parser_parse(&parser);
        if (!expr) break;

        if (count >= capacity) {
            capacity *= 2;
            exprs = realloc(exprs, capacity * sizeof(ast_node_t *));
        }
        exprs[count++] = expr;
    }

    if (parser.had_error) {
        fprintf(stderr, "%s\n", parser.error_message);
        for (size_t i = 0; i < count; i++) ast_free(exprs[i]);
        free(exprs);
        free(source);
        library_registry_free(lib_reg);
        return 1;
    }

    // Parse only mode
    if (parse_only) {
        for (size_t i = 0; i < count; i++) {
            ast_print(exprs[i]);
        }
        for (size_t i = 0; i < count; i++) {
            ast_free(exprs[i]);
        }
        free(exprs);
        free(source);
        library_registry_free(lib_reg);
        return 0;
    }

    // Check for library definitions and handle imports
    for (size_t i = 0; i < count; i++) {
        if (is_define_library(exprs[i])) {
            char *lib_error = NULL;
            library_t *lib = library_parse(exprs[i], input_file, &lib_error);
            if (!lib) {
                fprintf(stderr, "Error: %s\n", lib_error);
                free(lib_error);
                for (size_t j = 0; j < count; j++) ast_free(exprs[j]);
                free(exprs);
                free(source);
                library_registry_free(lib_reg);
                return 1;
            }
            library_registry_add(lib_reg, lib);
        }
    }

    // Macro expansion pass
    macro_env_t *macro_env = macro_env_create();
    char *macro_error = NULL;
    size_t expanded_count = 0;
    ast_node_t **expanded = macro_expand_toplevel(macro_env, exprs, count,
                                                   &expanded_count, &macro_error);
    if (macro_error) {
        fprintf(stderr, "Error: %s\n", macro_error);
        free(macro_error);
        macro_env_free(macro_env);
        for (size_t i = 0; i < count; i++) {
            ast_free(exprs[i]);
        }
        free(exprs);
        free(source);
        library_registry_free(lib_reg);
        return 1;
    }

    // Built-in libraries are already linked into generated programs.
    size_t program_count = 0;
    for (size_t i = 0; i < expanded_count; i++) {
        ast_node_t *form = expanded[i];
        if (!ast_is_pair(form) || !ast_is_symbol(ast_car(form)) ||
            strcmp(symbol_name(ast_car(form)), "import") != 0) {
            expanded[program_count++] = form;
            continue;
        }

        ast_node_t *imports = ast_cdr(form);
        for (; ast_is_pair(imports); imports = ast_cdr(imports)) {
            ast_node_t *name = ast_car(imports);
            if (!ast_is_pair(name) || !ast_is_symbol(ast_car(name))) break;
            ast_node_t *tail = ast_cdr(name);
            if (!ast_is_pair(tail) || !ast_is_symbol(ast_car(tail)) ||
                !ast_is_nil(ast_cdr(tail))) break;
            char *parts[] = {symbol_name(ast_car(name)), symbol_name(ast_car(tail))};
            if (!is_builtin_library(parts, 2)) break;
        }
        if (!ast_is_nil(imports)) {
            fprintf(stderr, "%s:%d: import requires plain built-in library names\n",
                    input_file, form->line);
            macro_env_free(macro_env);
            free(expanded);
            for (size_t j = 0; j < count; j++) ast_free(exprs[j]);
            free(exprs);
            free(source);
            library_registry_free(lib_reg);
            return 1;
        }
    }

    // Code generation
    FILE *out = stdout;
    if (output_file) {
        out = fopen(output_file, "w");
        if (!out) {
            fprintf(stderr, "Could not open output file: %s\n", output_file);
            macro_env_free(macro_env);
            free(expanded);
            for (size_t i = 0; i < count; i++) ast_free(exprs[i]);
            free(exprs);
            free(source);
            library_registry_free(lib_reg);
            return 1;
        }
    }

    codegen_t cg;
    codegen_init(&cg, out, input_file);
    codegen_emit_program(&cg, expanded, program_count);

    if (output_file) {
        fclose(out);
    }

    // Cleanup
    macro_env_free(macro_env);
    free(expanded);  // Array only, nodes are shared with exprs
    for (size_t i = 0; i < count; i++) {
        ast_free(exprs[i]);
    }
    free(exprs);
    free(source);
    library_registry_free(lib_reg);

    if (cg.had_error) {
        fprintf(stderr, "Error: %s\n", cg.error_message);
        return 1;
    }

    return 0;
}
