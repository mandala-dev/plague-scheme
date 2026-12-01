#include "parser.h"
#include "memory.h"
#include "runtime/utf8.h"
#include "runtime/unicode.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// AST constructors
ast_node_t *ast_nil(void) {
    ast_node_t *node = compiler_zalloc(sizeof(ast_node_t));
    node->type = AST_NIL;
    node->line = 0;
    node->column = 0;
    return node;
}

ast_node_t *ast_boolean(int value) {
    ast_node_t *node = compiler_zalloc(sizeof(ast_node_t));
    node->type = AST_BOOLEAN;
    node->value.boolean = value;
    return node;
}

ast_node_t *ast_fixnum(int64_t value) {
    ast_node_t *node = compiler_zalloc(sizeof(ast_node_t));
    node->type = AST_FIXNUM;
    node->value.fixnum = value;
    return node;
}

ast_node_t *ast_flonum(double value) {
    ast_node_t *node = compiler_zalloc(sizeof(ast_node_t));
    node->type = AST_FLONUM;
    node->value.flonum = value;
    return node;
}

ast_node_t *ast_rational(int64_t numerator, int64_t denominator) {
    ast_node_t *node = compiler_zalloc(sizeof(ast_node_t));
    node->type = AST_RATIONAL;
    node->value.rational.numerator = numerator;
    node->value.rational.denominator = denominator;
    return node;
}

ast_node_t *ast_char(uint32_t value) {
    ast_node_t *node = compiler_zalloc(sizeof(ast_node_t));
    node->type = AST_CHAR;
    node->value.character = value;
    return node;
}

ast_node_t *ast_string(const char *data, size_t length) {
    ast_node_t *node = compiler_zalloc(sizeof(ast_node_t));
    node->type = AST_STRING;
    node->value.string.data = compiler_copy_string(data, length);
    node->value.string.length = length;
    return node;
}

ast_node_t *ast_symbol(const char *name, size_t length) {
    ast_node_t *node = compiler_zalloc(sizeof(ast_node_t));
    node->type = AST_SYMBOL;
    node->value.symbol.name = compiler_copy_string(name, length);
    node->value.symbol.length = length;
    return node;
}

ast_node_t *ast_pair(ast_node_t *car, ast_node_t *cdr) {
    ast_node_t *node = compiler_zalloc(sizeof(ast_node_t));
    node->type = AST_PAIR;
    node->value.pair.car = car;
    node->value.pair.cdr = cdr;
    return node;
}

ast_node_t *ast_vector(ast_node_t **elements, size_t length) {
    ast_node_t *node = compiler_zalloc(sizeof(ast_node_t));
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

ast_node_t *ast_syntax_node(ast_node_t *node) {
    if (node && (node->type == AST_LABEL || node->type == AST_REFERENCE) && node->value.label.syntax_target)
        return node->value.label.syntax_target;
    return node;
}

ast_node_t *ast_car(ast_node_t *node) {
    if (!ast_is_pair(node)) return NULL;
    return ast_syntax_node(node->value.pair.car);
}

ast_node_t *ast_cdr(ast_node_t *node) {
    if (!ast_is_pair(node)) return NULL;
    return ast_syntax_node(node->value.pair.cdr);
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

int ast_symbol_named(ast_node_t *node, const char *name) {
    return ast_is_symbol(node) && node->value.symbol.length == strlen(name) &&
           !memcmp(symbol_name(node), name, node->value.symbol.length);
}

char *symbol_name(ast_node_t *node) {
    return node->value.symbol.name;
}

const char *identifier_key(ast_node_t *node) {
    return node->value.symbol.key ? node->value.symbol.key : symbol_name(node);
}

void ast_free(ast_node_t *node) {
    while (node && node->type == AST_PAIR) {
        ast_node_t *next = node->value.pair.cdr;
        ast_free(node->value.pair.car);
        free(node);
        node = next;
    }
    if (!node) return;

    switch (node->type) {
        case AST_LABEL: ast_free(node->value.label.node); break;
        case AST_NUMBER_TEXT:
        case AST_STRING:
            free(node->value.string.data);
            break;
        case AST_SYMBOL:
            free(node->value.symbol.name);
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
        case AST_LABEL:
            printf("#%zu=", node->value.label.id);
            ast_print_impl(node->value.label.node, depth + 1);
            break;
        case AST_REFERENCE:
            printf("#%zu#", node->value.label.id);
            break;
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
        case AST_NUMBER_TEXT: printf("%s",node->value.string.data); break;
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
    parser_init_case(parser, source, filename, 0);
}

void parser_init_case(parser_t *parser, const char *source, const char *filename, int fold_case) {
    lexer_init(&parser->lexer, source);
    parser->lexer.fold_case = fold_case;
    parser->current = lexer_next(&parser->lexer);
    parser->had_error = 0;
    parser->incomplete = 0;
    parser->from_eval_datum = 0;
    parser->depth = 0;
    parser->labels = NULL;
    parser->label_count = 0;
    parser->error_message[0] = '\0';
    parser->filename = filename ? filename : "<unknown>";
}

static void parser_error(parser_t *parser, const char *message) {
    if (parser->had_error) return;
    parser->had_error = 1;
    parser->incomplete = parser->current.type == TOK_EOF ||
        (parser->current.type == TOK_ERROR && strncmp(message, "Unterminated", 12) == 0);
    snprintf(parser->error_message, sizeof(parser->error_message),
             "%s:%d:%d: %s",
             parser->filename, parser->current.line, parser->current.column, message);
}

// Reader allocations belong to the partially built datum until it is returned.
static void parser_oom(parser_t *parser) {
    parser_error(parser, "out of memory while reading datum");
    parser->incomplete = 0;
}

static void *parse_alloc(parser_t *parser, size_t size) {
    void *p = calloc(1, size);
    if (!p) parser_oom(parser);
    return p;
}

static ast_node_t *parse_node(parser_t *parser, ast_type_t type) {
    ast_node_t *node = parse_alloc(parser, sizeof(*node));
    if (node) node->type = type;
    return node;
}

static ast_node_t *parse_spelling(parser_t *parser, ast_type_t type, const char *s, size_t n) {
    ast_node_t *node = parse_node(parser, type);
    if (!node) return NULL;
    char *bytes = parse_alloc(parser, n + 1);
    if (!bytes) { free(node); return NULL; }
    memcpy(bytes, s, n);
    if (type == AST_SYMBOL) {
        node->value.symbol.name = bytes;
        node->value.symbol.length = n;
    } else {
        node->value.string.data = bytes;
        node->value.string.length = n;
    }
    return node;
}

static void advance_parser(parser_t *parser) {
    if (parser->lexer.stream) parser->current.type = TOK_PENDING;
    else parser->current = lexer_next(&parser->lexer);
}

static int check(parser_t *parser, token_type_t type) {
    if (parser->current.type == TOK_PENDING) parser->current = lexer_next(&parser->lexer);
    return parser->current.type == type;
}

static int match_parser(parser_t *parser, token_type_t type) {
    if (!check(parser, type)) return 0;
    advance_parser(parser);
    return 1;
}

static ast_node_t *parse_list(parser_t *parser);
static ast_node_t *parse_vector(parser_t *parser);

static ast_node_t *parse_token(parser_t *parser);

typedef struct datum_label {
    struct datum_label *next;
    const char *digits;
    size_t length;
    ast_node_t *node;
} datum_label_t;

ast_node_t *ast_label_target(ast_node_t *node) {
    while (node->type == AST_LABEL || node->type == AST_REFERENCE)
        node = node->value.label.node;
    return node;
}

static void finish_labels(parser_t *parser) {
    for (datum_label_t *entry = parser->labels; entry;) {
        if (!parser->had_error) {
            ast_node_t *node = entry->node;
            size_t hops = 0;
            while (node->type == AST_LABEL || node->type == AST_REFERENCE) {
                if (++hops > 2 * parser->label_count) {
                    parser->had_error = 1;
                    snprintf(parser->error_message, sizeof(parser->error_message),
                             "%s:%d:%d: Datum label has no concrete value", parser->filename,
                             entry->node->line, entry->node->column);
                    break;
                }
                node = node->value.label.node;
            }
        }
        datum_label_t *next = entry->next;
        free(entry);
        entry = next;
    }
    parser->labels = NULL;
    parser->label_count = 0;
}

static ast_node_t *parse_label(parser_t *parser, token_t token) {
    int definition = token.type == TOK_LABEL;
    const char *digits = token.start + 1;
    size_t length = token.length - 2;
    while (length > 1 && *digits == '0') { digits++; length--; }
    datum_label_t *entry = parser->labels;
    while (entry && (length != entry->length || memcmp(digits, entry->digits, length))) entry = entry->next;
    if (definition == (entry != NULL)) {
        parser_error(parser, definition ? "Duplicate datum label" : "Undefined datum label");
        return NULL;
    }
    ast_node_t *node = parse_node(parser, AST_NIL);
    if (!node) return NULL;
    advance_parser(parser);
    if (!definition) {
        node->type = AST_REFERENCE;
        node->value.label.node = entry->node;
        node->value.label.id = entry->node->value.label.id;
        // An unfinished definition is a back edge. Leave it as datum syntax
        // so that no evaluator or macro list traversal can follow a cycle.
        node->value.label.syntax_target = entry->node->value.label.syntax_target;
        return node;
    }
    entry = parse_alloc(parser, sizeof(*entry));
    if (!entry) { free(node); return NULL; }
    *entry = (datum_label_t){parser->labels, digits, length, node};
    parser->labels = entry;
    node->type = AST_LABEL;
    node->value.label.id = parser->label_count++;
    node->value.label.node = parser_parse_datum(parser);
    if (!node->value.label.node) { free(node); return NULL; }
    if (parser->from_eval_datum) {
        ast_node_t *target = node->value.label.node;
        // The eval writer introduces labels only for pairs and vectors.
        if (target->type == AST_PAIR || target->type == AST_VECTOR) {
            node->value.label.syntax_target = target;
            target->datum_label = node;
        }
    }
    return node;
}

static int skip_datum_comments(parser_t *parser) {
    while (match_parser(parser, TOK_DATUM_COMMENT)) {
        datum_label_t *saved = parser->labels;
        size_t count = parser->label_count;
        parser->labels = NULL;
        parser->label_count = 0;
        ast_node_t *discarded = parser_parse_datum(parser);
        finish_labels(parser);
        parser->labels = saved;
        parser->label_count = count;
        if (!discarded) return 0;
        ast_free(discarded);
        if (parser->had_error) return 0;
    }
    return 1;
}

ast_node_t *parser_parse_datum(parser_t *parser) {
    if (parser->depth >= 256) {
        parser_error(parser, "Datum nesting limit exceeded");
        return NULL;
    }
    parser->depth++;
    ast_node_t *node = NULL;
    if (skip_datum_comments(parser)) {
        token_t start = parser->current;
        node = parse_token(parser);
        if (node) {
            node->filename = parser->filename;
            node->line = start.line;
            node->column = start.column;
        }
    }
    parser->depth--;
    return node;
}

static ast_node_t *parse_text(parser_t *parser, token_t token) {
    int bar = token.type == TOK_BAR_SYMBOL;
    ast_node_t *node = parse_spelling(parser, bar ? AST_SYMBOL : AST_STRING, token.start + 1, token.length - 2);
    if (!node) return NULL;
    char *bytes = bar ? node->value.symbol.name : node->value.string.data;
    const char *p = token.start + 1, *end = token.start + token.length - 1;
    size_t used = 0;
    while (p < end) {
        if (*p != '\\') {
            uint32_t cp;
            unsigned n = utf8_decode(p, (size_t)(end - p), &cp);
            if (!n) goto invalid;
            memcpy(bytes + used, p, n);
            used += n; p += n;
            continue;
        }
        p++;
        switch (*p++) {
            case 'a': bytes[used++] = '\a'; break;
            case 'b': bytes[used++] = '\b'; break;
            case 't': bytes[used++] = '\t'; break;
            case 'n': bytes[used++] = '\n'; break;
            case 'r': bytes[used++] = '\r'; break;
            case '\\': bytes[used++] = '\\'; break;
            case '"': bytes[used++] = '"'; break;
            case '|': bytes[used++] = '|'; break;
            case 'x': {
                uint32_t cp;
                if (!read_hex_scalar(&p, end, &cp) || p == end || *p++ != ';') goto invalid;
                used += utf8_encode(cp, bytes + used);
                break;
            }
            case ' ': case '\t': case '\n': case '\r':
                if (bar) goto invalid;
                p--;
                while (p < end && (*p == ' ' || *p == '\t')) p++;
                if (p == end || (*p != '\r' && *p != '\n')) goto invalid;
                if (*p++ == '\r' && p < end && *p == '\n') p++;
                while (p < end && (*p == ' ' || *p == '\t')) p++;
                break;
            default: goto invalid;
        }
    }
    bytes[used] = 0;
    if (bar && memchr(bytes, 0, used)) {
        // Keep datum spelling length-delimited. Lexical tables use C strings;
        // FE cannot occur in UTF-8 and FF is reserved for macro-generated keys.
        char *both = parse_alloc(parser, 2 * (used + 1));
        if (!both) { ast_free(node); return NULL; }
        memcpy(both, bytes, used);
        char *key = both + used + 1;
        for (size_t i = 0; i < used; i++) key[i] = bytes[i] ? bytes[i] : (char)0xfe;
        free(bytes);
        node->value.symbol.name = both;
        node->value.symbol.key = key;
    }
    if (bar) node->value.symbol.length = used;
    else node->value.string.length = used;
    advance_parser(parser);
    return node;
invalid:
    ast_free(node);
    parser_error(parser, "Invalid escape or UTF-8 scalar");
    return NULL;
}

static ast_node_t *parse_token(parser_t *parser) {
    if (parser->had_error) return NULL;

    token_t tok = parser->current;

    switch (tok.type) {
        case TOK_BOOLEAN: case TOK_NUMBER: case TOK_CHAR: {
            ast_node_t *node = parse_node(parser, AST_FIXNUM);
            if (!node) return NULL;
            if (tok.type == TOK_BOOLEAN) {
                node->type = AST_BOOLEAN;
                node->value.boolean = tok.value.boolean;
            } else if (tok.type == TOK_CHAR) {
                node->type = AST_CHAR;
                node->value.character = tok.value.character;
            } else if (tok.is_rational) {
                node->type = AST_RATIONAL;
                node->value.rational.numerator = tok.value.rational.numerator;
                node->value.rational.denominator = tok.value.rational.denominator;
            } else if (tok.is_float) {
                node->type = AST_FLONUM;
                node->value.flonum = tok.value.flonum;
            } else node->value.fixnum = tok.value.integer;
            advance_parser(parser);
            return node;
        }
        case TOK_NUMBER_TEXT:
            advance_parser(parser);
            return parse_spelling(parser, AST_NUMBER_TEXT, tok.start, tok.length);
        case TOK_LABEL: case TOK_REFERENCE: return parse_label(parser, tok);
        case TOK_STRING: case TOK_BAR_SYMBOL:
            return parse_text(parser, tok);
        case TOK_SYMBOL: {
            advance_parser(parser);
            ast_node_t *node;
            if (tok.fold_case) {
                char *folded = parse_alloc(parser, 12 * tok.length + 1);
                if (!folded) return NULL;
                size_t used = 0;
                for (size_t pos = 0; pos < tok.length;) {
                    uint32_t cp, mapped[3];
                    unsigned width = utf8_decode(tok.start + pos, tok.length - pos, &cp);
                    if (!width) {
                        free(folded);
                        parser_error(parser, "invalid UTF-8 identifier");
                        return NULL;
                    }
                    pos += width;
                    unsigned count = unicode_full_case(cp, CASE_FOLD, mapped);
                    for (unsigned i = 0; i < count; i++)
                        used += utf8_encode(mapped[i], folded + used);
                }
                node = parse_spelling(parser, AST_SYMBOL, folded, used);
                free(folded);
            } else
                node = parse_spelling(parser, AST_SYMBOL, tok.start, tok.length);
            return node;
        }
        case TOK_LPAREN:
        case TOK_LBRACKET: {
            return parse_list(parser);
        }
        case TOK_BYTEVEC_START:
        case TOK_VECTOR_START: {
            return parse_vector(parser);
        }
        case TOK_QUOTE: case TOK_QUASIQUOTE: case TOK_UNQUOTE: case TOK_UNQUOTE_SPLICING: {
            const char *name = tok.type == TOK_QUOTE ? "quote" : tok.type == TOK_QUASIQUOTE ? "quasiquote" :
                               tok.type == TOK_UNQUOTE ? "unquote" : "unquote-splicing";
            advance_parser(parser);
            ast_node_t *quoted = parser_parse_datum(parser);
            if (!quoted) return NULL;
            ast_node_t *form = parse_node(parser, AST_PAIR);
            if (!form) { ast_free(quoted); return NULL; }
            ast_node_t *args = parse_node(parser, AST_PAIR);
            if (!args) { free(form); ast_free(quoted); return NULL; }
            form->value.pair.cdr = args;
            args->value.pair.car = quoted;
            args->value.pair.cdr = parse_node(parser, AST_NIL);
            if (!args->value.pair.cdr) { ast_free(form); return NULL; }
            ast_node_t *head = parse_spelling(parser, AST_SYMBOL, name, strlen(name));
            if (!head) { ast_free(form); return NULL; }
            head->filename = parser->filename;
            head->line = tok.line;
            head->column = tok.column;
            form->value.pair.car = head;
            return form;
        }
        case TOK_EOF:
            parser_error(parser, "Unterminated datum");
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
    token_type_t close = check(parser, TOK_LPAREN) ? TOK_RPAREN : TOK_RBRACKET;
    advance_parser(parser);
    ast_node_t *head = NULL;
    ast_node_t **tail = &head;
    while (skip_datum_comments(parser)) {
        if (match_parser(parser, close)) {
            *tail = parse_node(parser, AST_NIL);
            if (*tail) return head;
            break;
        }
        if (check(parser, TOK_EOF)) {
            parser_error(parser, "Unterminated list");
            break;
        }
        if (head && match_parser(parser, TOK_DOT)) {
            *tail = parser_parse_datum(parser);
            if (*tail && skip_datum_comments(parser) && match_parser(parser, close)) return head;
            parser_error(parser, "Expected closing delimiter after dotted pair");
            break;
        }
        *tail = parse_node(parser, AST_PAIR);
        if (!*tail) break;
        (*tail)->value.pair.car = parser_parse_datum(parser);
        if (!(*tail)->value.pair.car) break;
        tail = &(*tail)->value.pair.cdr;
    }
    ast_free(head);
    return NULL;
}

static ast_node_t *parse_vector(parser_t *parser) {
    int bytes = check(parser, TOK_BYTEVEC_START);
    advance_parser(parser);
    ast_node_t *node = parse_node(parser, bytes ? AST_BYTEVECTOR : AST_VECTOR);
    if (!node) return NULL;
    size_t count = 0, capacity = 0;
    while (skip_datum_comments(parser)) {
        if (match_parser(parser, TOK_RPAREN)) return node;
        if (check(parser, TOK_EOF)) { parser_error(parser, "Unterminated vector"); break; }
        if (count == capacity) {
            size_t width = bytes ? 1 : sizeof(ast_node_t *);
            if (capacity > SIZE_MAX / width / 2) { parser_oom(parser); break; }
            capacity = capacity ? 2 * capacity : 8;
            void *old = bytes ? (void *)node->value.bytevector.data : (void *)node->value.vector.elements;
            void *next = realloc(old, capacity * width);
            if (!next) { parser_oom(parser); break; }
            if (bytes) node->value.bytevector.data = next;
            else node->value.vector.elements = next;
        }
        ast_node_t *elem = parser_parse_datum(parser);
        if (!elem) break;
        if (bytes) {
            if (elem->type != AST_FIXNUM || elem->value.fixnum < 0 || elem->value.fixnum > 255) {
                parser->had_error = 1;
                snprintf(parser->error_message, sizeof(parser->error_message), "%s:%d:%d: Expected an exact byte",
                         parser->filename, elem->line, elem->column);
                ast_free(elem);
                break;
            }
            node->value.bytevector.data[count++] = (uint8_t)elem->value.fixnum;
            node->value.bytevector.length = count;
            ast_free(elem);
        } else {
            node->value.vector.elements[count++] = elem;
            node->value.vector.length = count;
        }
    }
    ast_free(node);
    return NULL;
}

ast_node_t *parser_parse(parser_t *parser) {
    if (!skip_datum_comments(parser) || check(parser, TOK_EOF)) return NULL;
    ast_node_t *node = parser_parse_datum(parser);
    finish_labels(parser);
    if (parser->had_error) { ast_free(node); return NULL; }
    return node;
}
