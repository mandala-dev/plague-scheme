#ifndef PSCM_PARSER_H
#define PSCM_PARSER_H

#include "lexer.h"
#include <stdint.h>

typedef enum {
    AST_NIL,
    AST_BOOLEAN,
    AST_FIXNUM,
    AST_FLONUM,
    AST_RATIONAL,
    AST_CHAR,
    AST_STRING,
    AST_SYMBOL,
    AST_PAIR,
    AST_VECTOR,
    AST_BYTEVECTOR,
    AST_LABEL, AST_REFERENCE, AST_NUMBER_TEXT
} ast_type_t;

typedef struct ast_node ast_node_t;

struct ast_node {
    ast_type_t type;
    const char *filename; // Borrowed from the source owner.
    int line;
    int column;
    // On the concrete target of a shared eval datum, keep the label used to
    // reconstruct its identity when the node is consumed as a literal.
    ast_node_t *datum_label;
    union {
        struct { ast_node_t *node, *syntax_target; size_t id; } label;
        int boolean;
        int64_t fixnum;
        double flonum;
        struct {
            int64_t numerator;
            int64_t denominator;
        } rational;
        uint32_t character;
        struct {
            char *data;
            size_t length;
        } string;
        struct {
            char *name;
            const char *key; // Lexical identity for an introduced identifier.
            size_t length;
        } symbol;
        struct {
            ast_node_t *car;
            ast_node_t *cdr;
        } pair;
        struct {
            ast_node_t **elements;
            size_t length;
        } vector;
        struct {
            uint8_t *data;
            size_t length;
        } bytevector;
    } value;
};

typedef struct {
    lexer_t lexer;
    token_t current;
    int had_error;
    int incomplete;
    int from_eval_datum;
    unsigned depth;
    struct datum_label *labels;
    size_t label_count;
    char error_message[512];
    const char *filename;
} parser_t;

void parser_init_case(parser_t *parser, const char *source, const char *filename, int fold_case);
void parser_init(parser_t *parser, const char *source, const char *filename);
ast_node_t *parser_parse(parser_t *parser);
ast_node_t *parser_parse_datum(parser_t *parser);
ast_node_t *ast_label_target(ast_node_t *node);
ast_node_t *ast_syntax_node(ast_node_t *node);
void ast_free(ast_node_t *node);
void ast_print(ast_node_t *node);

// AST constructors
ast_node_t *ast_nil(void);
ast_node_t *ast_boolean(int value);
ast_node_t *ast_fixnum(int64_t value);
ast_node_t *ast_flonum(double value);
ast_node_t *ast_rational(int64_t numerator, int64_t denominator);
ast_node_t *ast_char(uint32_t value);
ast_node_t *ast_string(const char *data, size_t length);
ast_node_t *ast_symbol(const char *name, size_t length);
ast_node_t *ast_pair(ast_node_t *car, ast_node_t *cdr);
ast_node_t *ast_vector(ast_node_t **elements, size_t length);

// List utilities
int ast_is_nil(ast_node_t *node);
int ast_is_pair(ast_node_t *node);
ast_node_t *ast_car(ast_node_t *node);
ast_node_t *ast_cdr(ast_node_t *node);
size_t ast_list_length(ast_node_t *node);

// Symbol utilities
int ast_is_symbol(ast_node_t *node);
int ast_symbol_named(ast_node_t *node, const char *name);
char *symbol_name(ast_node_t *node);
const char *identifier_key(ast_node_t *node);

#endif // PSCM_PARSER_H
