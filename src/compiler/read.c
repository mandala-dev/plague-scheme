#include "read.h"
#include "runtime/prims.h"
#include "runtime/session.h"
#include <stdarg.h>
#include <string.h>

enum { SOURCE_LIMIT = 65536 };

typedef struct datum_binding {
    struct datum_binding *next;
    ast_node_t *node;
    scm_val value;
} datum_binding_t;

static scm_val atomic_datum(ast_node_t *node) {
    switch (node->type) {
        case AST_NIL: return SCM_NIL;
        case AST_BOOLEAN: return node->value.boolean ? SCM_TRUE : SCM_FALSE;
        case AST_FIXNUM: return scm_from_fixnum(node->value.fixnum);
        case AST_NUMBER_TEXT: return scm_number_from_text(node->value.string.data,node->value.string.length,10);
        case AST_FLONUM: return scm_make_flonum(node->value.flonum);
        case AST_RATIONAL: return scm_make_rational(node->value.rational.numerator,
                                                   node->value.rational.denominator);
        case AST_STRING: return scm_make_string(node->value.string.data, node->value.string.length);
        case AST_SYMBOL: return scm_make_symbol(node->value.symbol.name, node->value.symbol.length);
        case AST_CHAR: return scm_make_char(node->value.character);
        case AST_BYTEVECTOR: {
            scm_val value = scm_make_bytevector(node->value.bytevector.length, 0);
            scm_bytevector_t *v = scm_to_ptr(value);
            if (v->length) memcpy(v->data, node->value.bytevector.data, v->length);
            return value;
        }
        default: scm_runtime_error("expected an atomic datum");
    }
}

static void build_datum(ast_node_t *node, datum_binding_t **bindings, scm_val *out) {
    for (;;) {
        // Syntax navigation can present a label's concrete target directly.
        // Follow raw datum edges here and publish shells before visiting children.
        datum_binding_t *label = NULL;
        if (node->datum_label) node = node->datum_label;
        if (node->type == AST_LABEL || node->type == AST_REFERENCE) {
            node = ast_label_target(node);
            for (datum_binding_t *entry = *bindings; entry; entry = entry->next) {
                if (entry->node == node) { *out = entry->value; return; }
            }
            label = scm_session_alloc(sizeof(*label));
            *label = (datum_binding_t){*bindings, node, SCM_VOID};
            *bindings = label;
        }
        if (node->type == AST_PAIR) {
            *out = scm_cons(SCM_VOID, SCM_NIL);
            if (label) label->value = *out;
            scm_pair_t *p = scm_to_ptr(*out);
            build_datum(node->value.pair.car, bindings, &p->car);
            out = &p->cdr;
            node = node->value.pair.cdr;
        } else if (node->type == AST_VECTOR) {
            *out = scm_make_vector(node->value.vector.length, SCM_VOID);
            if (label) label->value = *out;
            scm_vector_t *v = scm_to_ptr(*out);
            for (size_t i = 0; i < v->length; i++)
                build_datum(node->value.vector.elements[i], bindings, &v->elements[i]);
            return;
        } else {
            *out = atomic_datum(node);
            if (label) label->value = *out;
            return;
        }
    }
}

scm_val scm_datum_value(ast_node_t *node) {
    datum_binding_t *bindings = NULL;
    scm_val result;
    build_datum(node, &bindings, &result);
    while (bindings) {
        datum_binding_t *next = bindings->next;
        scm_session_free(bindings);
        bindings = next;
    }
    return result;
}

static void dispose_read_datum(void *data) {
    ast_free(*(ast_node_t **)data);
}

scm_val scm_read(int argc, ...) {
    scm_val port = scm_current_input_port();
    if (argc) {
        va_list args;
        va_start(args, argc);
        port = va_arg(args, scm_val);
        va_end(args);
    }
    if (!scm_is_input_port(port)) scm_runtime_error("read: expected an input port");
    scm_port_t *input = scm_to_ptr(port);
    if (input->closed || !(input->flags & SCM_PORT_TEXTUAL)) scm_runtime_error("read: expected an open textual input port");
    ast_node_t **node = scm_session_object(sizeof(*node), NULL, dispose_read_datum);
    char *buffer = scm_session_alloc(SOURCE_LIMIT + 1);
    parser_t parser;
    parser_init(&parser, "", input->name);
    lexer_init_stream(&parser.lexer, input, scm_port_get_byte, scm_port_unget_byte, buffer, SOURCE_LIMIT);
    parser.lexer.fold_case = input->fold_case;
    parser.current.type = TOK_PENDING;
    *node = parser_parse(&parser);
    input->fold_case = parser.lexer.fold_case;
    int ok = lexer_finish_stream(&parser.lexer);
    scm_session_free(buffer);
    if (!ok) scm_runtime_error("read: %s", parser.lexer.stream_error);
    if (parser.had_error) return scm_io_error(SCM_READ_ERROR, parser.error_message, port);
    scm_val value = *node ? scm_datum_value(*node) : SCM_EOF;
    ast_free(*node);
    *node = NULL;
    scm_session_free(node);
    return value;
}

