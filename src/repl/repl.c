#include "../runtime/types.h"
#include "../runtime/prims.h"
#include "../compiler/lexer.h"
#include "../compiler/parser.h"
#include "../compiler/macros.h"
#include "../compiler/codegen.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * Simple REPL for Plagnostic Scheme
 *
 * This REPL compiles each expression to C, then executes it.
 * It maintains state between expressions by keeping track of
 * definitions.
 *
 * Note: This is a "compile-and-run" REPL, not an interpreter.
 * Each expression is compiled to C and dynamically executed.
 * For now, we use a simpler approach: just compile and print.
 */

#define MAX_INPUT 4096

static char input_buffer[MAX_INPUT];
static size_t input_pos = 0;

// Read a line, handling multi-line input for incomplete expressions
static int read_line(const char *prompt) {
    printf("%s", prompt);
    fflush(stdout);

    if (!fgets(input_buffer + input_pos, MAX_INPUT - input_pos, stdin)) {
        return 0;  // EOF
    }

    input_pos += strlen(input_buffer + input_pos);
    return 1;
}

// Check if input has balanced parentheses
static int is_complete(const char *input) {
    int depth = 0;
    int in_string = 0;
    int in_comment = 0;

    for (const char *p = input; *p; p++) {
        if (in_comment) {
            if (*p == '\n') in_comment = 0;
            continue;
        }

        if (in_string) {
            if (*p == '\\' && p[1]) {
                p++;  // Skip escaped char
                continue;
            }
            if (*p == '"') in_string = 0;
            continue;
        }

        switch (*p) {
            case ';':
                in_comment = 1;
                break;
            case '"':
                in_string = 1;
                break;
            case '(':
            case '[':
                depth++;
                break;
            case ')':
            case ']':
                depth--;
                break;
        }
    }

    return depth == 0 && !in_string;
}

// Print welcome message
static void print_welcome(void) {
    printf("Plagnostic Scheme REPL\n");
    printf("Type expressions to evaluate. Use Ctrl+D to exit.\n");
    printf("Note: Each expression is compiled and evaluated.\n\n");
}

// Evaluate a single expression (compile-time evaluation for simple expressions)
static void eval_expr(const char *input, macro_env_t *macro_env) {
    // Parse the expression
    parser_t parser;
    parser_init(&parser, input, "<repl>");

    ast_node_t *expr = parser_parse(&parser);
    if (parser.had_error) {
        fprintf(stderr, "Parse error: %s\n", parser.error_message);
        return;
    }

    if (!expr) {
        return;  // Empty input
    }

    // Check for special REPL commands
    if (ast_is_pair(expr)) {
        ast_node_t *head = ast_car(expr);
        if (ast_is_symbol(head)) {
            const char *name = symbol_name(head);
            if (strcmp(name, "define-syntax") == 0) {
                // Register macro
                char *error = NULL;
                if (macro_parse_define_syntax(macro_env, expr, &error) < 0) {
                    fprintf(stderr, "Macro error: %s\n", error);
                    free(error);
                } else {
                    printf("; macro defined\n");
                }
                ast_free(expr);
                return;
            }
        }
    }

    // Expand macros
    char *error = NULL;
    ast_node_t *expanded = macro_expand(macro_env, expr, &error);
    if (error) {
        fprintf(stderr, "Expansion error: %s\n", error);
        free(error);
        ast_free(expr);
        return;
    }

    // For now, just print the expanded form
    // A full REPL would compile and execute this
    printf("; => ");
    ast_print(expanded);

    // TODO: Actually compile and run the expression
    // This would require:
    // 1. Generate C code for the expression
    // 2. Write to temp file
    // 3. Compile with C compiler
    // 4. Load and execute
    // For now, we just show the expanded AST

    if (expanded != expr) {
        // If macro expansion happened, expr was replaced
        // expanded shares structure with expr in current impl
    }
    ast_free(expr);
}

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;

    print_welcome();

    // Initialize macro environment
    macro_env_t *macro_env = macro_env_create();

    while (1) {
        // Clear input buffer
        input_buffer[0] = '\0';
        input_pos = 0;

        // Read first line
        if (!read_line("pscm> ")) {
            printf("\nGoodbye!\n");
            break;
        }

        // Read continuation lines if needed
        while (!is_complete(input_buffer)) {
            if (!read_line("... > ")) {
                printf("\nGoodbye!\n");
                macro_env_free(macro_env);
                return 0;
            }
        }

        // Skip empty input
        if (input_buffer[0] == '\0' || input_buffer[0] == '\n') {
            continue;
        }

        // Evaluate the expression
        eval_expr(input_buffer, macro_env);
    }

    macro_env_free(macro_env);
    return 0;
}
