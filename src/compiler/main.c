#include "control.h"
#include "lexer.h"
#include "parser.h"
#include "macros.h"
#include "codegen.h"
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
    fprintf(stderr, "  --repl       Start an evaluator REPL after compiled initialization\n");
    fprintf(stderr, "  --list-imports List imported names after expansion\n");
    fprintf(stderr, "  -t           Tokenize only (debug)\n");
    fprintf(stderr, "  -p           Parse only (debug)\n");
    fprintf(stderr, "  -h           Show this help\n");
}

int main(int argc, char **argv) {
    const char *input_file = NULL;
    const char *output_file = NULL;
    int tokenize_only = 0;
    int interactive = 0;
    int list_imports = 0;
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
        } else if (strcmp(argv[i], "--repl") == 0) {
            interactive = 1;
        } else if (strcmp(argv[i], "--list-imports") == 0) {
            list_imports = 1;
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

    // Read input file
    char *source = read_file(input_file);
    if (!source) {
        free(lib_paths);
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
        free(lib_paths);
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
        free(lib_paths);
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
        free(lib_paths);
        return 0;
    }

    // Macro expansion pass
    macro_env_t *macro_env = macro_env_create(input_file);
    char *macro_error = NULL;
    size_t expanded_count = 0;
    compiler_modules_t *modules = compiler_modules_create(macro_env, input_file, lib_paths, num_lib_paths);
    ast_node_t **expanded = compiler_expand_program(modules, exprs, count,
                                                   &expanded_count, &macro_error);
    if (macro_error) {
        fprintf(stderr, "Error: %s\n", macro_error);
        free(macro_error);
        compiler_modules_destroy(modules);
        macro_env_free(macro_env);
        for (size_t i = 0; i < count; i++) {
            ast_free(exprs[i]);
        }
        free(exprs);
        free(source);
        free(lib_paths);
        return 1;
    }

    size_t program_count = expanded_count;

    // Code generation
    FILE *out = stdout;
    if (output_file) {
        out = fopen(output_file, "w");
        if (!out) {
            fprintf(stderr, "Could not open output file: %s\n", output_file);
            compiler_modules_destroy(modules);
            macro_env_free(macro_env);
            free(expanded);
            for (size_t i = 0; i < count; i++) ast_free(exprs[i]);
            free(exprs);
            free(source);
            free(lib_paths);
            return 1;
        }
    }

    codegen_t cg = {0};
    if (list_imports) {
        macro_print_imports(macro_env, out);
    } else {
        expanded = lower_control(macro_env, expanded, &program_count);
        codegen_init(&cg, out, input_file);
        cg.repl_scope = interactive ? macro_env : NULL;
        cg.modules = compiler_module_images(modules);
        codegen_emit_program(&cg, expanded, program_count);
        codegen_destroy(&cg);
    }

    if (output_file) {
        fclose(out);
    }

    // Cleanup
    compiler_modules_destroy(modules);
    macro_env_free(macro_env);
    free(expanded);  // Array only, nodes are shared with exprs
    for (size_t i = 0; i < count; i++) {
        ast_free(exprs[i]);
    }
    free(exprs);
    free(source);
    free(lib_paths);

    if (cg.had_error) {
        fprintf(stderr, "Error: %s\n", cg.error_message);
        return 1;
    }

    return 0;
}
