#include "parser.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// Memory allocation helpers
static void *alloc(size_t size) {
    void *ptr = calloc(1, size);  // Zero-initialize for safety
    if (!ptr) {
        fprintf(stderr, "Out of memory\n");
        exit(1);
    }
    return ptr;
}

static char *str_dup(const char *s, size_t len) {
    char *dup = alloc(len + 1);
    memcpy(dup, s, len);
    dup[len] = '\0';
    return dup;
}

// AST constructors
ast_node_t *ast_nil(void) {
    ast_node_t *node = alloc(sizeof(ast_node_t));
    node->type = AST_NIL;
    node->line = 0;
    node->column = 0;
    return node;
}

ast_node_t *ast_boolean(int value) {
    ast_node_t *node = alloc(sizeof(ast_node_t));
    node->type = AST_BOOLEAN;
    node->value.boolean = value;
    return node;
}

ast_node_t *ast_fixnum(int64_t value) {
    ast_node_t *node = alloc(sizeof(ast_node_t));
    node->type = AST_FIXNUM;
    node->value.fixnum = value;
    return node;
}

ast_node_t *ast_flonum(double value) {
    ast_node_t *node = alloc(sizeof(ast_node_t));
    node->type = AST_FLONUM;
    node->value.flonum = value;
    return node;
}

ast_node_t *ast_rational(int64_t numerator, int64_t denominator) {
    ast_node_t *node = alloc(sizeof(ast_node_t));
    node->type = AST_RATIONAL;
    node->value.rational.numerator = numerator;
    node->value.rational.denominator = denominator;
    return node;
}

ast_node_t *ast_char(uint32_t value) {
    ast_node_t *node = alloc(sizeof(ast_node_t));
    node->type = AST_CHAR;
    node->value.character = value;
    return node;
}

ast_node_t *ast_string(const char *data, size_t length) {
    ast_node_t *node = alloc(sizeof(ast_node_t));
    node->type = AST_STRING;
    node->value.string.data = str_dup(data, length);
    node->value.string.length = length;
    return node;
}

ast_node_t *ast_symbol(const char *name, size_t length) {
    ast_node_t *node = alloc(sizeof(ast_node_t));
    node->type = AST_SYMBOL;
    node->value.symbol.name = str_dup(name, length);
    node->value.symbol.length = length;
    return node;
}

ast_node_t *ast_pair(ast_node_t *car, ast_node_t *cdr) {
    ast_node_t *node = alloc(sizeof(ast_node_t));
    node->type = AST_PAIR;
    node->value.pair.car = car;
    node->value.pair.cdr = cdr;
    return node;
}

ast_node_t *ast_vector(ast_node_t **elements, size_t length) {
    ast_node_t *node = alloc(sizeof(ast_node_t));
    node->type = AST_VECTOR;
    node->value.vector.elements = elements;
    node->value.vector.length = length;
    return node;
}

// List utilities
int ast_is_nil(ast_node_t *node) {
    return node && node->type == AST_NIL;
}

int ast_is_pair(ast_node_t *node) {
    return node && node->type == AST_PAIR;
}

ast_node_t *ast_car(ast_node_t *node) {
    if (!ast_is_pair(node)) return NULL;
    return node->value.pair.car;
}

ast_node_t *ast_cdr(ast_node_t *node) {
    if (!ast_is_pair(node)) return NULL;
    return node->value.pair.cdr;
}

size_t ast_list_length(ast_node_t *node) {
    size_t len = 0;
    while (ast_is_pair(node)) {
        len++;
        node = ast_cdr(node);
    }
    return len;
}

int ast_is_symbol(ast_node_t *node) {
    return node && node->type == AST_SYMBOL;
}

char *symbol_name(ast_node_t *node) {
    return node->value.symbol.name;
}

void ast_free(ast_node_t *node) {
    if (!node) return;

    switch (node->type) {
        case AST_STRING:
            free(node->value.string.data);
            break;
        case AST_SYMBOL:
            free(node->value.symbol.name);
            break;
        case AST_PAIR:
            ast_free(node->value.pair.car);
            ast_free(node->value.pair.cdr);
            break;
        case AST_VECTOR:
            for (size_t i = 0; i < node->value.vector.length; i++) {
                ast_free(node->value.vector.elements[i]);
            }
            free(node->value.vector.elements);
            break;
        case AST_BYTEVECTOR:
            free(node->value.bytevector.data);
            break;
        default:
            break;
    }
    free(node);
}

static void ast_print_impl(ast_node_t *node, int depth) {
    if (!node) {
        printf("NULL");
        return;
    }

    switch (node->type) {
        case AST_NIL:
            printf("()");
            break;
        case AST_BOOLEAN:
            printf("%s", node->value.boolean ? "#t" : "#f");
            break;
        case AST_FIXNUM:
            printf("%lld", (long long)node->value.fixnum);
            break;
        case AST_FLONUM:
            printf("%g", node->value.flonum);
            break;
        case AST_RATIONAL:
            printf("%lld/%lld", (long long)node->value.rational.numerator, (long long)node->value.rational.denominator);
            break;
        case AST_CHAR:
            if (node->value.character == ' ') printf("#\\space");
            else if (node->value.character == '\n') printf("#\\newline");
            else if (node->value.character == '\t') printf("#\\tab");
            else printf("#\\%c", (char)node->value.character);
            break;
        case AST_STRING:
            printf("\"%.*s\"", (int)node->value.string.length, node->value.string.data);
            break;
        case AST_SYMBOL:
            printf("%.*s", (int)node->value.symbol.length, node->value.symbol.name);
            break;
        case AST_PAIR: {
            printf("(");
            ast_print_impl(node->value.pair.car, depth + 1);
            ast_node_t *rest = node->value.pair.cdr;
            while (ast_is_pair(rest)) {
                printf(" ");
                ast_print_impl(rest->value.pair.car, depth + 1);
                rest = rest->value.pair.cdr;
            }
            if (!ast_is_nil(rest)) {
                printf(" . ");
                ast_print_impl(rest, depth + 1);
            }
            printf(")");
            break;
        }
        case AST_VECTOR:
            printf("#(");
            for (size_t i = 0; i < node->value.vector.length; i++) {
                if (i > 0) printf(" ");
                ast_print_impl(node->value.vector.elements[i], depth + 1);
            }
            printf(")");
            break;
        case AST_BYTEVECTOR:
            printf("#u8(");
            for (size_t i = 0; i < node->value.bytevector.length; i++) {
                if (i > 0) printf(" ");
                printf("%d", node->value.bytevector.data[i]);
            }
            printf(")");
            break;
    }
}

void ast_print(ast_node_t *node) {
    ast_print_impl(node, 0);
    printf("\n");
}

// Parser implementation
void parser_init(parser_t *parser, const char *source, const char *filename) {
    lexer_init(&parser->lexer, source);
    parser->current = lexer_next(&parser->lexer);
    parser->had_error = 0;
    parser->error_message[0] = '\0';
    parser->filename = filename ? filename : "<unknown>";
}

static void parser_error(parser_t *parser, const char *message) {
    parser->had_error = 1;
    snprintf(parser->error_message, sizeof(parser->error_message),
             "%s:%d:%d: %s",
             parser->filename, parser->current.line, parser->current.column, message);
}

static void advance_parser(parser_t *parser) {
    parser->current = lexer_next(&parser->lexer);
}

static int check(parser_t *parser, token_type_t type) {
    return parser->current.type == type;
}

static int match_parser(parser_t *parser, token_type_t type) {
    if (!check(parser, type)) return 0;
    advance_parser(parser);
    return 1;
}

static ast_node_t *parse_list(parser_t *parser);
static ast_node_t *parse_vector(parser_t *parser);

ast_node_t *parser_parse_datum(parser_t *parser) {
    if (parser->had_error) return NULL;

    token_t tok = parser->current;

    switch (tok.type) {
        case TOK_BOOLEAN: {
            advance_parser(parser);
            ast_node_t *node = ast_boolean(tok.value.boolean);
            node->line = tok.line;
            node->column = tok.column;
            return node;
        }
        case TOK_NUMBER: {
            advance_parser(parser);
            ast_node_t *node;
            if (tok.is_rational) {
                node = ast_rational(tok.value.rational.numerator, tok.value.rational.denominator);
            } else if (tok.is_float) {
                node = ast_flonum(tok.value.flonum);
            } else {
                node = ast_fixnum(tok.value.integer);
            }
            node->line = tok.line;
            node->column = tok.column;
            return node;
        }
        case TOK_CHAR: {
            advance_parser(parser);
            ast_node_t *node = ast_char(tok.value.character);
            node->line = tok.line;
            node->column = tok.column;
            return node;
        }
        case TOK_STRING: {
            advance_parser(parser);
            // Skip opening and closing quotes
            ast_node_t *node = ast_string(tok.start + 1, tok.length - 2);
            node->line = tok.line;
            node->column = tok.column;
            return node;
        }
        case TOK_SYMBOL: {
            advance_parser(parser);
            ast_node_t *node = ast_symbol(tok.start, tok.length);
            node->line = tok.line;
            node->column = tok.column;
            return node;
        }
        case TOK_LPAREN:
        case TOK_LBRACKET: {
            return parse_list(parser);
        }
        case TOK_VECTOR_START: {
            return parse_vector(parser);
        }
        case TOK_QUOTE: {
            advance_parser(parser);
            ast_node_t *quoted = parser_parse_datum(parser);
            if (!quoted) return NULL;
            return ast_pair(ast_symbol("quote", 5), ast_pair(quoted, ast_nil()));
        }
        case TOK_QUASIQUOTE: {
            advance_parser(parser);
            ast_node_t *quoted = parser_parse_datum(parser);
            if (!quoted) return NULL;
            return ast_pair(ast_symbol("quasiquote", 10), ast_pair(quoted, ast_nil()));
        }
        case TOK_UNQUOTE: {
            advance_parser(parser);
            ast_node_t *quoted = parser_parse_datum(parser);
            if (!quoted) return NULL;
            return ast_pair(ast_symbol("unquote", 7), ast_pair(quoted, ast_nil()));
        }
        case TOK_UNQUOTE_SPLICING: {
            advance_parser(parser);
            ast_node_t *quoted = parser_parse_datum(parser);
            if (!quoted) return NULL;
            return ast_pair(ast_symbol("unquote-splicing", 16), ast_pair(quoted, ast_nil()));
        }
        case TOK_EOF:
            return NULL;
        case TOK_ERROR:
            parser_error(parser, tok.start);
            return NULL;
        default:
            parser_error(parser, "Unexpected token");
            return NULL;
    }
}

static ast_node_t *parse_list(parser_t *parser) {
    token_type_t open_type = parser->current.type;
    token_type_t close_type = (open_type == TOK_LPAREN) ? TOK_RPAREN : TOK_RBRACKET;

    advance_parser(parser);

    // Empty list
    if (check(parser, close_type)) {
        advance_parser(parser);
        return ast_nil();
    }

    // Build list
    ast_node_t *first = parser_parse_datum(parser);
    if (!first) return NULL;

    ast_node_t *head = ast_pair(first, ast_nil());
    ast_node_t *tail = head;

    while (!check(parser, close_type) && !check(parser, TOK_EOF)) {
        if (check(parser, TOK_DOT)) {
            // Dotted pair
            advance_parser(parser);
            ast_node_t *cdr = parser_parse_datum(parser);
            if (!cdr) {
                ast_free(head);
                return NULL;
            }
            ast_free(tail->value.pair.cdr);
            tail->value.pair.cdr = cdr;

            if (!check(parser, close_type)) {
                parser_error(parser, "Expected closing delimiter after dotted pair");
                ast_free(head);
                return NULL;
            }
            break;
        }

        ast_node_t *elem = parser_parse_datum(parser);
        if (!elem) {
            ast_free(head);
            return NULL;
        }

        ast_node_t *new_pair = ast_pair(elem, ast_nil());
        ast_free(tail->value.pair.cdr);
        tail->value.pair.cdr = new_pair;
        tail = new_pair;
    }

    if (!match_parser(parser, close_type)) {
        parser_error(parser, "Unterminated list");
        ast_free(head);
        return NULL;
    }

    return head;
}

static ast_node_t *parse_vector(parser_t *parser) {
    advance_parser(parser);  // Skip #(

    // Count elements
    size_t capacity = 8;
    size_t count = 0;
    ast_node_t **elements = alloc(capacity * sizeof(ast_node_t *));

    while (!check(parser, TOK_RPAREN) && !check(parser, TOK_EOF)) {
        if (count >= capacity) {
            capacity *= 2;
            elements = realloc(elements, capacity * sizeof(ast_node_t *));
            if (!elements) {
                fprintf(stderr, "Out of memory\n");
                exit(1);
            }
        }

        ast_node_t *elem = parser_parse_datum(parser);
        if (!elem) {
            for (size_t i = 0; i < count; i++) {
                ast_free(elements[i]);
            }
            free(elements);
            return NULL;
        }
        elements[count++] = elem;
    }

    if (!match_parser(parser, TOK_RPAREN)) {
        parser_error(parser, "Unterminated vector");
        for (size_t i = 0; i < count; i++) {
            ast_free(elements[i]);
        }
        free(elements);
        return NULL;
    }

    return ast_vector(elements, count);
}

ast_node_t *parser_parse(parser_t *parser) {
    if (check(parser, TOK_EOF)) {
        return NULL;
    }
    return parser_parse_datum(parser);
}
