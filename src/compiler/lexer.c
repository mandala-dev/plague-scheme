#include "lexer.h"
#include "runtime/utf8.h"
#include "runtime/unicode.h"
#include "runtime/number_text.h"
#include <errno.h>
#include <ctype.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>

void lexer_init(lexer_t *lex, const char *source) {
    memset(lex, 0, sizeof(*lex));
    lex->source = source;
    lex->current = source;
    lex->start = source;
    lex->line = 1;
    lex->column = 1;
    lex->start_line = 1;
    lex->start_column = 1;
}

void lexer_init_stream(lexer_t *lex, void *stream, int (*get_byte)(void *),
                       int (*unget_byte)(void *, int), char *buffer, size_t capacity) {
    buffer[0] = 0;
    lexer_init(lex, buffer);
    lex->stream = stream;
    lex->get_byte = get_byte;
    lex->unget_byte = unget_byte;
    lex->buffer = buffer;
    lex->capacity = capacity;
}

static char lookahead(lexer_t *lex, size_t offset) {
    if (!lex->stream) return lex->current[offset];
    size_t pos = (size_t)(lex->current - lex->source) + offset;
    while (pos >= lex->buffered && !lex->eof && !lex->stream_error) {
        int c = lex->get_byte(lex->stream);
        if (c < 0) {
            lex->eof = 1;
            if (c != EOF) lex->stream_error = "Stream read failed";
        } else if (lex->buffered == lex->capacity) {
            lex->unget_byte(lex->stream, c);
            lex->stream_error = "Datum exceeds reader size limit";
        } else if (!c) {
            lex->stream_error = "NUL in textual input";
        } else {
            lex->buffer[lex->buffered++] = (char)c;
            lex->buffer[lex->buffered] = 0;
        }
    }
    return pos < lex->buffered ? lex->buffer[pos] : 0;
}

int lexer_finish_stream(lexer_t *lex) {
    size_t consumed = (size_t)(lex->current - lex->source);
    while (lex->buffered > consumed) {
        if (lex->unget_byte(lex->stream, (unsigned char)lex->buffer[--lex->buffered]) == EOF) {
            lex->stream_error = "Cannot restore unread input";
            break;
        }
    }
    return !lex->stream_error;
}

static int is_at_end(lexer_t *lex) {
    return lookahead(lex, 0) == '\0';
}

static char advance(lexer_t *lex) {
    char c = *lex->current++;
    if (c == '\r' || c == '\n') {
        if (c == '\r' || lex->current - lex->source < 2 || lex->current[-2] != '\r') lex->line++;
        lex->column = 1;
    } else {
        lex->column++;
    }
    return c;
}

static char peek(lexer_t *lex) {
    return lookahead(lex, 0);
}

static char peek_next(lexer_t *lex) {
    if (is_at_end(lex)) return '\0';
    return lookahead(lex, 1);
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
                while (peek(lex) != '\n' && peek(lex) != '\r' && !is_at_end(lex)) {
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
    tok.fold_case = lex->fold_case;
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
    tok.fold_case = lex->fold_case;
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
    if ((unsigned char)c >= 0x80) return 1;
    if (isalpha((unsigned char)c)) return 1;
    // R7RS extended alphabetic characters
    return c == '!' || c == '$' || c == '%' || c == '&' || c == '*' ||
           c == '/' || c == ':' || c == '<' || c == '=' || c == '>' ||
           c == '?' || c == '@' || c == '^' || c == '_' || c == '~';
}

static int is_symbol_char(char c) {
    return is_symbol_start(c) || isdigit((unsigned char)c) || c == '+' || c == '-' || c == '.' || c == '@';
}

static token_t scan_delimited(lexer_t *lex, char delimiter) {
    while (peek(lex) != delimiter && !is_at_end(lex)) {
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
        return error_token(lex, delimiter == '|' ? "Unterminated identifier" : "Unterminated string");
    }

    advance(lex);  // Closing quote
    return make_token(lex, delimiter == '|' ? TOK_BAR_SYMBOL : TOK_STRING);
}

static int delimiter(char c) {
    return !c || isspace((unsigned char)c) || strchr("()[];\"|`',#", c) != NULL;
}

static int is_hex_digit(char c) { return hex_digit((unsigned char)c) >= 0; }

static token_t parse_numeric_token(lexer_t *lex, token_t tok, int required) {
    number_literal_t n;
    if (!parse_number_text(tok.start, tok.length, 10, &n))
        return required ? error_token(lex, "invalid or out-of-range numeric literal")
                        : make_token(lex, TOK_SYMBOL);
    tok.type = TOK_NUMBER;
    if (n.rectangular || n.polar || n.real.wide)
        tok.type = TOK_NUMBER_TEXT;
    else if (!n.real.d) {
        tok.is_float = 1;
        tok.is_exact = 0;
        tok.value.flonum = n.real.f;
    } else if (n.real.d == 1)
        tok.value.integer = n.real.n;
    else {
        tok.is_rational = 1;
        tok.value.rational.numerator = n.real.n;
        tok.value.rational.denominator = n.real.d;
    }
    return tok;
}

static token_t scan_number(lexer_t *lex) {
    while (!delimiter(peek(lex)))
        advance(lex);
    return parse_numeric_token(lex, make_token(lex, TOK_NUMBER), 1);
}

static token_t scan_symbol(lexer_t *lex) {
    while (is_symbol_char(peek(lex))) advance(lex);
    for (const char *p = lex->start; p < lex->current;) {
        uint32_t cp;
        unsigned n = utf8_decode(p, (size_t)(lex->current - p), &cp);
        if (!n) return error_token(lex, "Invalid UTF-8 identifier");
        if (cp >= 128 && !(unicode_properties(cp) & (p == lex->start ? U_ID_INITIAL : U_ID_SUBSEQUENT)))
            return error_token(lex, "Invalid identifier character");
        p += n;
    }
    return make_token(lex, TOK_SYMBOL);
}

static token_t prefixed_number(lexer_t *lex, char prefix) {
    (void)prefix;
    if (peek(lex) == '#') {
        advance(lex);
        if (!is_at_end(lex)) advance(lex);
    }
    return scan_number(lex);
}

static token_t scan_hash(lexer_t *lex) {
    if (is_at_end(lex)) return error_token(lex, "Unterminated # prefix");
    char c = advance(lex);

    if (isdigit((unsigned char)c)) {
        while (isdigit((unsigned char)peek(lex))) advance(lex);
        if (match(lex, '=')) return make_token(lex, TOK_LABEL);
        if (match(lex, '#')) return make_token(lex, TOK_REFERENCE);
        return error_token(lex, "Expected = or # after datum label");
    }
    switch (c) {
        case ';': return make_token(lex, TOK_DATUM_COMMENT);
        case 't': case 'T': case 'f': case 'F': {
            int truth = tolower((unsigned char)c) == 't';
            if (!delimiter(peek(lex))) {
                const char *suffix = truth ? "rue" : "alse";
                while (*suffix && tolower((unsigned char)peek(lex)) == *suffix) {
                    advance(lex); suffix++;
                }
                if (*suffix || !delimiter(peek(lex))) return error_token(lex, "Invalid boolean");
            }
            token_t tok = make_token(lex, TOK_BOOLEAN);
            tok.value.boolean = truth;
            return tok;
        }
        case 'b': case 'B': case 'o': case 'O': case 'd': case 'D': case 'x': case 'X':
        case 'e': case 'E': case 'i': case 'I':
            return prefixed_number(lex, c);
        case '\\': {
            // Character literal
            if (is_at_end(lex)) {
                return error_token(lex, "Unterminated character literal");
            }

            if ((unsigned char)peek(lex) >= 0x80) {
                size_t len = 0;
                unsigned first = (unsigned char)peek(lex);
                size_t width = first < 0xe0 ? 2 : first < 0xf0 ? 3 : 4;
                while (len < width && lookahead(lex, len)) len++;
                uint32_t scalar;
                unsigned n = utf8_decode(lex->current, len, &scalar);
                if (!n) return error_token(lex, "Invalid UTF-8 character");
                while (n--) advance(lex);
                if (!delimiter(peek(lex))) return error_token(lex, "Invalid character delimiter");
                token_t tok = make_token(lex, TOK_CHAR);
                tok.value.character = scalar;
                return tok;
            }
            if ((peek(lex) == 'x' || (lex->fold_case && peek(lex) == 'X')) && is_hex_digit(peek_next(lex))) {
                advance(lex);
                const char *digits = lex->current;
                while (is_symbol_char(peek(lex))) advance(lex);
                token_t tok = make_token(lex, TOK_CHAR);
                if (!read_hex_scalar(&digits, lex->current, &tok.value.character) || digits != lex->current)
                    return error_token(lex, "Invalid hexadecimal character");
                return tok;
            }
            // Named characters
            if (isalpha((unsigned char)peek(lex))) {
                const char *name_start = lex->current;
                while (isalpha((unsigned char)peek(lex))) {
                    advance(lex);
                }
                size_t name_len = (size_t)(lex->current - name_start);
                if (!delimiter(peek(lex))) return error_token(lex, "Invalid character delimiter");
                char folded[10];
                if (lex->fold_case && name_len > 1 && name_len < sizeof(folded)) {
                    for (size_t i = 0; i < name_len; i++)
                        folded[i] = (char)tolower((unsigned char)name_start[i]);
                    folded[name_len] = 0;
                    name_start = folded;
                }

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
    for (;;) {
        skip_whitespace(lex);
        lex->start = lex->current;
        lex->start_line = lex->line;
        lex->start_column = lex->column;
        if (peek(lex) == '#' && peek_next(lex) == '!') {
            advance(lex); advance(lex);
            const char *word = lex->current;
            while (is_symbol_char(peek(lex))) advance(lex);
            size_t n = (size_t)(lex->current - word);
            if (n == 9 && !memcmp(word, "fold-case", 9)) lex->fold_case = 1;
            else if (n == 12 && !memcmp(word, "no-fold-case", 12)) lex->fold_case = 0;
            else return error_token(lex, "Unknown reader directive");
            continue;
        }
        if (peek(lex) != '#' || peek_next(lex) != '|') break;
        advance(lex); advance(lex);
        size_t depth = 1;
        while (depth) {
            if (is_at_end(lex)) return error_token(lex, "Unterminated block comment");
            char c = advance(lex);
            if (c == '#' && match(lex, '|')) depth++;
            else if (c == '|' && match(lex, '#')) depth--;
        }
    }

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
            if (isdigit((unsigned char)peek(lex))) return scan_number(lex);
            if (is_symbol_char(peek(lex))) return scan_symbol(lex);
            return make_token(lex, TOK_DOT);
        case '\'': return make_token(lex, TOK_QUOTE);
        case '`': return make_token(lex, TOK_QUASIQUOTE);
        case ',':
            if (match(lex, '@')) {
                return make_token(lex, TOK_UNQUOTE_SPLICING);
            }
            return make_token(lex, TOK_UNQUOTE);
        case '"':
        case '|':
            return scan_delimited(lex, c);
        case '#':
            return scan_hash(lex);
        case '+':
        case '-':
            // Could be number or symbol
            if (isdigit((unsigned char)peek(lex)) || (peek(lex) == '.' && isdigit((unsigned char)peek_next(lex)))) {
                return scan_number(lex);
            }
            if (peek(lex) && strchr("iInN", peek(lex))) {
                token_t token=scan_symbol(lex);
                return token.type==TOK_SYMBOL ? parse_numeric_token(lex,token,0) : token;
            }
            // Fall through to symbol
            return scan_symbol(lex);
        default:
            if (isdigit((unsigned char)c)) {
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
    int saved_fold = lex->fold_case;
    int saved_start_line = lex->start_line;
    int saved_start_column = lex->start_column;

    token_t tok = lexer_next(lex);

    // Restore state
    lex->current = saved_current;
    lex->start = saved_start;
    lex->line = saved_line;
    lex->column = saved_column;
    lex->fold_case = saved_fold;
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
        case TOK_NUMBER_TEXT: return "NUMBER";
        case TOK_NUMBER: return "NUMBER";
        case TOK_STRING: return "STRING";
        case TOK_BAR_SYMBOL: return "BAR_SYMBOL";
        case TOK_LABEL: return "LABEL";
        case TOK_REFERENCE: return "REFERENCE";
        case TOK_DATUM_COMMENT: return "DATUM_COMMENT";
        case TOK_BOOLEAN: return "BOOLEAN";
        case TOK_CHAR: return "CHAR";
        case TOK_VECTOR_START: return "VECTOR_START";
        case TOK_BYTEVEC_START: return "BYTEVEC_START";
        case TOK_ERROR: return "ERROR";
        default: return "UNKNOWN";
    }
}
