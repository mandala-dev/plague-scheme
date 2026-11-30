#ifndef PSCM_LEXER_H
#define PSCM_LEXER_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    TOK_EOF = 0,
    TOK_LPAREN,       // (
    TOK_RPAREN,       // )
    TOK_LBRACKET,     // [
    TOK_RBRACKET,     // ]
    TOK_DOT,          // .
    TOK_QUOTE,        // '
    TOK_QUASIQUOTE,   // `
    TOK_UNQUOTE,      // ,
    TOK_UNQUOTE_SPLICING, // ,@
    TOK_SYMBOL,
    TOK_NUMBER,
    TOK_STRING,
    TOK_BOOLEAN,      // #t #f
    TOK_CHAR,         // #\x
    TOK_VECTOR_START, // #(
    TOK_BYTEVEC_START,// #u8(
    TOK_ERROR
} token_type_t;

typedef struct {
    token_type_t type;
    const char *start;    // Pointer into source
    size_t length;
    int line;
    int column;
    union {
        int64_t integer;      // For TOK_NUMBER (integer)
        double flonum;        // For TOK_NUMBER (float)
        int boolean;          // For TOK_BOOLEAN
        uint32_t character;   // For TOK_CHAR (Unicode codepoint)
        struct {              // For TOK_NUMBER (rational)
            int64_t numerator;
            int64_t denominator;
        } rational;
    } value;
    int is_float;         // Whether number is float
    int is_rational;      // Whether number is rational (a/b)
    int is_exact;         // Whether number is exact (#e prefix or integer/rational)
} token_t;

typedef struct {
    const char *source;
    const char *current;
    const char *start;    // Start of current token
    int line;
    int column;
    int start_line;
    int start_column;
} lexer_t;

void lexer_init(lexer_t *lex, const char *source);
token_t lexer_next(lexer_t *lex);
token_t lexer_peek(lexer_t *lex);
const char *token_type_name(token_type_t type);

#endif // PSCM_LEXER_H
