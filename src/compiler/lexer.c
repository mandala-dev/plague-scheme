#include "lexer.h"
#include "runtime/types.h"
#include <errno.h>
#include <ctype.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>

void lexer_init(lexer_t *lex, const char *source) {
    lex->source = source;
    lex->current = source;
    lex->start = source;
    lex->line = 1;
    lex->column = 1;
    lex->start_line = 1;
    lex->start_column = 1;
}

static int is_at_end(lexer_t *lex) {
    return *lex->current == '\0';
}

static char advance(lexer_t *lex) {
    char c = *lex->current++;
    if (c == '\n') {
        lex->line++;
        lex->column = 1;
    } else {
        lex->column++;
    }
    return c;
}

static char peek(lexer_t *lex) {
    return *lex->current;
}

static char peek_next(lexer_t *lex) {
    if (is_at_end(lex)) return '\0';
    return lex->current[1];
}

static int match(lexer_t *lex, char expected) {
    if (is_at_end(lex)) return 0;
    if (*lex->current != expected) return 0;
    advance(lex);
    return 1;
}

static void skip_whitespace(lexer_t *lex) {
    for (;;) {
        char c = peek(lex);
        switch (c) {
            case ' ':
            case '\t':
            case '\r':
            case '\n':
                advance(lex);
                break;
            case ';':
                // Line comment
                while (peek(lex) != '\n' && !is_at_end(lex)) {
                    advance(lex);
                }
                break;
            default:
                return;
        }
    }
}

static token_t make_token(lexer_t *lex, token_type_t type) {
    token_t tok;
    tok.type = type;
    tok.start = lex->start;
    tok.length = (size_t)(lex->current - lex->start);
    tok.line = lex->start_line;
    tok.column = lex->start_column;
    tok.value.integer = 0;
    tok.is_float = 0;
    tok.is_rational = 0;
    tok.is_exact = 1;  // Integers are exact by default
    return tok;
}

static token_t error_token(lexer_t *lex, const char *message) {
    token_t tok;
    tok.type = TOK_ERROR;
    tok.start = message;
    tok.length = strlen(message);
    tok.line = lex->start_line;
    tok.column = lex->start_column;
    tok.value.integer = 0;
    tok.is_float = 0;
    tok.is_rational = 0;
    tok.is_exact = 1;
    return tok;
}

static int is_symbol_start(char c) {
    if (isalpha(c)) return 1;
    // R7RS extended alphabetic characters
    return c == '!' || c == '$' || c == '%' || c == '&' || c == '*' ||
           c == '/' || c == ':' || c == '<' || c == '=' || c == '>' ||
           c == '?' || c == '^' || c == '_' || c == '~';
}

static int is_symbol_char(char c) {
    return is_symbol_start(c) || isdigit(c) || c == '+' || c == '-' || c == '.' || c == '@';
}

static token_t scan_string(lexer_t *lex) {
    while (peek(lex) != '"' && !is_at_end(lex)) {
        if (peek(lex) == '\\') {
            advance(lex);  // Skip backslash
            if (!is_at_end(lex)) {
                advance(lex);  // Skip escaped char
            }
        } else {
            advance(lex);
        }
    }

    if (is_at_end(lex)) {
        return error_token(lex, "Unterminated string");
    }

    advance(lex);  // Closing quote
    return make_token(lex, TOK_STRING);
}

static token_t scan_number(lexer_t *lex) {
    token_t tok;
    const char *number_start = lex->start[0] == '#' ? lex->start + 2 : lex->start;

    // Consume remaining digits
    while (isdigit(peek(lex))) {
        advance(lex);
    }

    // Check for rational: n/d
    if (peek(lex) == '/' && isdigit(peek_next(lex))) {
        advance(lex);  // Consume '/'
        while (isdigit(peek(lex))) {
            advance(lex);
        }
        tok = make_token(lex, TOK_NUMBER);
        tok.is_rational = 1;
        tok.is_exact = 1;
        // Parse numerator and denominator from the token text
        char *slash = NULL;
        errno = 0;
        tok.value.rational.numerator = strtoll(number_start, &slash, 10);
        tok.value.rational.denominator = strtoll(slash + 1, NULL, 10);
        if (errno == ERANGE) return error_token(lex, "rational literal out of range");
        return tok;
    }

    // Check for decimal point
    if (peek(lex) == '.' && (isdigit(peek_next(lex)) || !is_symbol_char(peek_next(lex)))) {
        advance(lex);  // Consume '.'
        while (isdigit(peek(lex))) {
            advance(lex);
        }
    }

    // Check for exponent
    if (peek(lex) == 'e' || peek(lex) == 'E') {
        advance(lex);
        if (peek(lex) == '+' || peek(lex) == '-') {
            advance(lex);
        }
        while (isdigit(peek(lex))) {
            advance(lex);
        }
    }

    tok = make_token(lex, TOK_NUMBER);

    // Parse the value
    char *end;
    // Check if it has a decimal point or exponent
    const char *p = number_start;
    int has_float = 0;
    while (p < lex->current) {
        if (*p == '.' || *p == 'e' || *p == 'E') {
            has_float = 1;
            break;
        }
        p++;
    }

    if (has_float) {
        tok.is_float = 1;
        tok.is_exact = 0;
        tok.value.flonum = strtod(number_start, &end);
        if (end != lex->current) return error_token(lex, "invalid decimal literal");
        if (!isfinite(tok.value.flonum) && !(lex->start[0] == '#' &&
            (lex->start[1] == 'e' || lex->start[1] == 'E'))) {
            return error_token(lex, "inexact literal out of range");
        }
    } else {
        tok.is_float = 0;
        tok.is_exact = 1;
        errno = 0;
        tok.value.integer = strtoll(number_start, &end, 10);
        if (end == number_start || end != lex->current) {
            return error_token(lex, "invalid integer literal");
        }
        if (errno == ERANGE || tok.value.integer < SCM_FIXNUM_MIN ||
            tok.value.integer > SCM_FIXNUM_MAX) {
            return error_token(lex, "integer literal out of range");
        }
    }

    return tok;
}

static int is_hex_digit(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static token_t scan_number_radix(lexer_t *lex, int radix) {
    token_t tok;
    int64_t value = 0;
    int sign = 1;

    // Handle sign
    if (peek(lex) == '-') {
        sign = -1;
        advance(lex);
    } else if (peek(lex) == '+') {
        advance(lex);
    }

    int64_t limit = sign < 0 ? -SCM_FIXNUM_MIN : SCM_FIXNUM_MAX;

    // Parse digits
    while (1) {
        char c = peek(lex);
        int digit = -1;
        if (c >= '0' && c <= '9') digit = c - '0';
        else if (c >= 'a' && c <= 'f') digit = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') digit = c - 'A' + 10;
        if (digit < 0 || digit >= radix) break;
        if (value > (limit - digit) / radix) {
            return error_token(lex, "integer literal out of range");
        }
        value = value * radix + digit;
        advance(lex);
    }

    tok = make_token(lex, TOK_NUMBER);
    tok.is_exact = 1;
    tok.value.integer = sign * value;
    return tok;
}

// Parse the decimal digits directly so #e does not round through a double.
static token_t exact_decimal(lexer_t *lex, token_t tok) {
    const char *digit = lex->start + 2;
    int negative = *digit == '-';
    if (*digit == '-' || *digit == '+') digit++;

    const char *end = digit;
    const char *significant_end = digit;
    int64_t fractional_digits = 0;
    int64_t trailing_zeroes = 0;
    int after_point = 0;
    while (end < lex->current && *end != 'e' && *end != 'E') {
        if (*end == '.') {
            after_point = 1;
        } else {
            fractional_digits += after_point;
            if (*end == '0') {
                trailing_zeroes++;
            } else {
                significant_end = end + 1;
                trailing_zeroes = 0;
            }
        }
        end++;
    }

    int64_t exponent = 0;
    if (end < lex->current) {
        char *exponent_end;
        errno = 0;
        exponent = strtoll(end + 1, &exponent_end, 10);
        if (exponent_end == end + 1 || exponent_end != lex->current) {
            return error_token(lex, "invalid exact decimal exponent");
        }
        if (errno == ERANGE) return error_token(lex, "exact decimal literal out of range");
    }

    int64_t numerator = 0;
    for (; digit < significant_end; digit++) {
        if (*digit == '.') continue;
        int value = *digit - '0';
        if (numerator > (INT64_MAX - value) / 10) {
            return error_token(lex, "exact decimal literal out of range");
        }
        numerator = numerator * 10 + value;
    }

    int64_t denominator = 1;
    if (numerator != 0) {
        // A nonzero int64 significand cannot cancel an exponent this far out.
        int64_t decimal_places = fractional_digits - trailing_zeroes;
        if (exponent > decimal_places + 64 || exponent < decimal_places - 64) {
            return error_token(lex, "exact decimal literal out of range");
        }
        exponent -= decimal_places;
        while (exponent > 0) {
            if (numerator > INT64_MAX / 10) {
                return error_token(lex, "exact decimal literal out of range");
            }
            numerator *= 10;
            exponent--;
        }
        int twos = (int)-exponent;
        int fives = twos;
        while (twos > 0 && numerator % 2 == 0) {
            numerator /= 2;
            twos--;
        }
        while (fives > 0 && numerator % 5 == 0) {
            numerator /= 5;
            fives--;
        }
        while (twos-- > 0) {
            if (denominator > SCM_FIXNUM_MAX / 2) {
                return error_token(lex, "exact decimal literal out of range");
            }
            denominator *= 2;
        }
        while (fives-- > 0) {
            if (denominator > SCM_FIXNUM_MAX / 5) {
                return error_token(lex, "exact decimal literal out of range");
            }
            denominator *= 5;
        }
    }

    if (numerator > (negative ? -SCM_FIXNUM_MIN : SCM_FIXNUM_MAX)) {
        return error_token(lex, "exact decimal literal out of range");
    }
    tok.is_float = 0;
    tok.is_rational = 1;
    tok.value.rational.numerator = negative ? -numerator : numerator;
    tok.value.rational.denominator = denominator;
    return tok;
}

static token_t scan_symbol(lexer_t *lex) {
    while (is_symbol_char(peek(lex))) {
        advance(lex);
    }
    return make_token(lex, TOK_SYMBOL);
}

static token_t scan_hash(lexer_t *lex) {
    char c = advance(lex);

    switch (c) {
        case 't':
        case 'T': {
            // #t or #true
            if (peek(lex) == 'r' || peek(lex) == 'R') {
                // Could be #true
                const char *pos = lex->current;
                (void)pos;
                if (match(lex, 'r') && match(lex, 'u') && match(lex, 'e')) {
                    // It's #true
                }
            }
            token_t tok = make_token(lex, TOK_BOOLEAN);
            tok.value.boolean = 1;
            return tok;
        }
        case 'f':
        case 'F': {
            // #f or #false
            if (peek(lex) == 'a' || peek(lex) == 'A') {
                // Could be #false
                if (match(lex, 'a') && match(lex, 'l') && match(lex, 's') && match(lex, 'e')) {
                    // It's #false
                }
            }
            token_t tok = make_token(lex, TOK_BOOLEAN);
            tok.value.boolean = 0;
            return tok;
        }
        case 'b':
        case 'B': {
            // Binary number #b1010
            return scan_number_radix(lex, 2);
        }
        case 'o':
        case 'O': {
            // Octal number #o777
            return scan_number_radix(lex, 8);
        }
        case 'd':
        case 'D': {
            // Decimal number #d123 (explicit)
            return scan_number_radix(lex, 10);
        }
        case 'x':
        case 'X': {
            // Hexadecimal number #xDEADBEEF
            return scan_number_radix(lex, 16);
        }
        case 'e':
        case 'E': {
            // Exact number prefix #e
            if (peek(lex) == '+' || peek(lex) == '-') advance(lex);
            token_t tok = scan_number(lex);
            tok.is_exact = 1;
            if (tok.is_float) return exact_decimal(lex, tok);
            return tok;
        }
        case 'i':
        case 'I': {
            // Inexact number prefix #i
            if (peek(lex) == '+' || peek(lex) == '-') advance(lex);
            token_t tok = scan_number(lex);
            tok.is_exact = 0;
            // If it was parsed as integer or rational, convert to float
            if (!tok.is_float) {
                if (tok.is_rational) {
                    tok.value.flonum = (double)tok.value.rational.numerator / (double)tok.value.rational.denominator;
                } else {
                    tok.value.flonum = (double)tok.value.integer;
                }
                tok.is_float = 1;
                tok.is_rational = 0;
            }
            return tok;
        }
        case '\\': {
            // Character literal
            if (is_at_end(lex)) {
                return error_token(lex, "Unterminated character literal");
            }

            // Named characters
            if (isalpha(peek(lex))) {
                const char *name_start = lex->current;
                while (isalpha(peek(lex))) {
                    advance(lex);
                }
                size_t name_len = (size_t)(lex->current - name_start);

                token_t tok = make_token(lex, TOK_CHAR);

                if (name_len == 1) {
                    tok.value.character = (uint32_t)name_start[0];
                } else if (strncmp(name_start, "space", 5) == 0 && name_len == 5) {
                    tok.value.character = ' ';
                } else if (strncmp(name_start, "newline", 7) == 0 && name_len == 7) {
                    tok.value.character = '\n';
                } else if (strncmp(name_start, "tab", 3) == 0 && name_len == 3) {
                    tok.value.character = '\t';
                } else if (strncmp(name_start, "return", 6) == 0 && name_len == 6) {
                    tok.value.character = '\r';
                } else if (strncmp(name_start, "null", 4) == 0 && name_len == 4) {
                    tok.value.character = '\0';
                } else if (strncmp(name_start, "alarm", 5) == 0 && name_len == 5) {
                    tok.value.character = '\a';
                } else if (strncmp(name_start, "backspace", 9) == 0 && name_len == 9) {
                    tok.value.character = '\b';
                } else if (strncmp(name_start, "escape", 6) == 0 && name_len == 6) {
                    tok.value.character = 0x1B;
                } else if (strncmp(name_start, "delete", 6) == 0 && name_len == 6) {
                    tok.value.character = 0x7F;
                } else {
                    return error_token(lex, "Unknown character name");
                }
                return tok;
            } else {
                // Single character
                token_t tok = make_token(lex, TOK_CHAR);
                tok.value.character = (uint32_t)advance(lex);
                return tok;
            }
        }
        case '(': {
            return make_token(lex, TOK_VECTOR_START);
        }
        case 'u': {
            // #u8(
            if (match(lex, '8') && match(lex, '(')) {
                return make_token(lex, TOK_BYTEVEC_START);
            }
            return error_token(lex, "Invalid # syntax");
        }
        default:
            return error_token(lex, "Invalid # syntax");
    }
}

token_t lexer_next(lexer_t *lex) {
    skip_whitespace(lex);

    lex->start = lex->current;
    lex->start_line = lex->line;
    lex->start_column = lex->column;

    if (is_at_end(lex)) {
        return make_token(lex, TOK_EOF);
    }

    char c = advance(lex);

    switch (c) {
        case '(': return make_token(lex, TOK_LPAREN);
        case ')': return make_token(lex, TOK_RPAREN);
        case '[': return make_token(lex, TOK_LBRACKET);
        case ']': return make_token(lex, TOK_RBRACKET);
        case '.':
            // Check for ellipsis (...)
            if (peek(lex) == '.' && peek_next(lex) == '.') {
                advance(lex);  // Consume second dot
                advance(lex);  // Consume third dot
                return make_token(lex, TOK_SYMBOL);
            }
            return make_token(lex, TOK_DOT);
        case '\'': return make_token(lex, TOK_QUOTE);
        case '`': return make_token(lex, TOK_QUASIQUOTE);
        case ',':
            if (match(lex, '@')) {
                return make_token(lex, TOK_UNQUOTE_SPLICING);
            }
            return make_token(lex, TOK_UNQUOTE);
        case '"':
            return scan_string(lex);
        case '#':
            return scan_hash(lex);
        case '+':
        case '-':
            // Could be number or symbol
            if (isdigit(peek(lex))) {
                return scan_number(lex);
            }
            // Fall through to symbol
            return scan_symbol(lex);
        default:
            if (isdigit(c)) {
                return scan_number(lex);
            }
            if (is_symbol_start(c)) {
                return scan_symbol(lex);
            }
            return error_token(lex, "Unexpected character");
    }
}

token_t lexer_peek(lexer_t *lex) {
    // Save state
    const char *saved_current = lex->current;
    const char *saved_start = lex->start;
    int saved_line = lex->line;
    int saved_column = lex->column;
    int saved_start_line = lex->start_line;
    int saved_start_column = lex->start_column;

    token_t tok = lexer_next(lex);

    // Restore state
    lex->current = saved_current;
    lex->start = saved_start;
    lex->line = saved_line;
    lex->column = saved_column;
    lex->start_line = saved_start_line;
    lex->start_column = saved_start_column;

    return tok;
}

const char *token_type_name(token_type_t type) {
    switch (type) {
        case TOK_EOF: return "EOF";
        case TOK_LPAREN: return "LPAREN";
        case TOK_RPAREN: return "RPAREN";
        case TOK_LBRACKET: return "LBRACKET";
        case TOK_RBRACKET: return "RBRACKET";
        case TOK_DOT: return "DOT";
        case TOK_QUOTE: return "QUOTE";
        case TOK_QUASIQUOTE: return "QUASIQUOTE";
        case TOK_UNQUOTE: return "UNQUOTE";
        case TOK_UNQUOTE_SPLICING: return "UNQUOTE_SPLICING";
        case TOK_SYMBOL: return "SYMBOL";
        case TOK_NUMBER: return "NUMBER";
        case TOK_STRING: return "STRING";
        case TOK_BOOLEAN: return "BOOLEAN";
        case TOK_CHAR: return "CHAR";
        case TOK_VECTOR_START: return "VECTOR_START";
        case TOK_BYTEVEC_START: return "BYTEVEC_START";
        case TOK_ERROR: return "ERROR";
        default: return "UNKNOWN";
    }
}
