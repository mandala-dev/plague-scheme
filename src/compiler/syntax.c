#include "syntax.h"
#include "read.h"
#include "runtime/prims.h"
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>

typedef struct syntax_block {
    struct syntax_block *next;
    size_t used, capacity;
    void *data[];
} syntax_block_t;

void syntax_clear(syntax_storage_t *storage) {
    while (storage->blocks) {
        syntax_block_t *block = storage->blocks;
        storage->blocks = block->next;
        free(block);
    }
    storage->bytes = 0;
}

typedef struct capture {
    struct capture *children;
    size_t length;
    ast_node_t *datum;
} capture_t;

typedef struct variable {
    struct variable *next;
    ast_node_t *pattern;
    unsigned depth;
    capture_t root;
} variable_t;

typedef struct {
    syntax_storage_t *storage;
    syntax_context_t context;
    const char *ellipsis;
    ast_node_t *literals;
    variable_t *variables;
    size_t path[128];
    size_t operations;
    const char **error;
    jmp_buf abort;
} expansion_t;

static void fail(expansion_t *e, const char *message) {
    *e->error = message;
    longjmp(e->abort, 1);
}

static void *allocate(expansion_t *e, size_t size) {
    syntax_storage_t *s = e->storage;
    size = (size + sizeof(void *) - 1) / sizeof(void *);
    syntax_block_t *block = s->blocks;
    if (!block || block->capacity - block->used < size) {
        size_t capacity = size > 256 ? size : 256;
        size_t bytes = sizeof(*block) + capacity * sizeof(void *);
        if (bytes > 8 * 1024 * 1024 || s->bytes > 8 * 1024 * 1024 - bytes)
            fail(e, "macro expansion storage limit exceeded");
        block = calloc(1, bytes);
        if (!block) fail(e, "out of memory expanding macro");
        block->capacity = capacity;
        block->next = s->blocks;
        s->blocks = block;
        s->bytes += bytes;
    }
    void *result = block->data + block->used;
    block->used += size;
    return result;
}

static size_t pairs(ast_node_t *p) {
    size_t n = 0;
    for (; ast_is_pair(p); p = ast_cdr(p)) n++;
    return n;
}

static int proper(ast_node_t *p) {
    while (ast_is_pair(p)) p = ast_cdr(p);
    return ast_is_nil(p);
}

/* Visit identifier spellings once along the serialized datum's owned edges.
   References point back to a node already serialized at its definition. */
void syntax_identifiers(ast_node_t *datum, void (*visit)(void *, ast_node_t *), void *context) {
    while (datum) {
        switch (datum->type) {
        case AST_PAIR:
            syntax_identifiers(datum->value.pair.car, visit, context);
            datum = datum->value.pair.cdr;
            break;
        case AST_LABEL:
            datum = datum->value.label.node;
            break;
        case AST_VECTOR:
            for (size_t i = 0; i < datum->value.vector.length; i++)
                syntax_identifiers(datum->value.vector.elements[i], visit, context);
            return;
        case AST_SYMBOL:
            visit(context, datum);
            return;
        default:
            return;
        }
    }
}

const char *syntax_validate(ast_node_t *form) {
    if (!ast_is_pair(form) || !ast_is_symbol(ast_car(form))) return "expected syntax-rules transformer";
    ast_node_t *args = ast_cdr(form);
    if (ast_is_pair(args) && ast_is_symbol(ast_car(args))) args = ast_cdr(args);
    if (!ast_is_pair(args) || !proper(ast_car(args))) return "expected syntax-rules literal list";
    for (ast_node_t *p = ast_car(args); ast_is_pair(p); p = ast_cdr(p))
        if (!ast_is_symbol(ast_car(p))) return "expected identifier in syntax-rules literal list";
    ast_node_t *rules = ast_cdr(args);
    if (!proper(rules)) return "invalid syntax-rules clause list";
    for (; ast_is_pair(rules); rules = ast_cdr(rules)) {
        ast_node_t *r = ast_car(rules);
        if (!proper(r) || pairs(r) != 2 || !ast_is_pair(ast_car(r)) || !ast_is_symbol(ast_car(ast_car(r))))
            return "expected a macro pattern and template";
    }
    return NULL;
}

static ast_node_t *vector_items(expansion_t *e, ast_node_t *v) {
    ast_node_t *tail = allocate(e, sizeof(*tail));
    tail->type = AST_NIL;
    for (size_t i = v->value.vector.length; i; i--) {
        ast_node_t *cell = allocate(e, sizeof(*cell));
        cell->type = AST_PAIR;
        cell->value.pair.car = ast_syntax_node(v->value.vector.elements[i - 1]);
        cell->value.pair.cdr = tail;
        tail = cell;
    }
    return tail;
}

static void tick(expansion_t *e) {
    if (++e->operations > 1000000) fail(e, "macro expansion work limit exceeded");
}

static variable_t *variable(expansion_t *e, ast_node_t *symbol) {
    for (variable_t *v = e->variables; v; v = v->next) {
        tick(e);
        if (!strcmp(identifier_key(symbol), identifier_key(v->pattern))) return v;
    }
    return NULL;
}

static ast_node_t *literal(expansion_t *e, ast_node_t *symbol) {
    for (ast_node_t *p = e->literals; ast_is_pair(p); p = ast_cdr(p))
        if (!strcmp(identifier_key(symbol), identifier_key(ast_car(p)))) return ast_car(p);
    return NULL;
}

static int auxiliary(expansion_t *e, ast_node_t *id, const char *name) {
    if (!ast_is_symbol(id)) return 0;
    return e->context.auxiliary ? e->context.auxiliary(e->context.context, id, name) : ast_symbol_named(id, name);
}

static int ellipsis(expansion_t *e, ast_node_t *id) {
    return e->ellipsis ? ast_is_symbol(id) && !strcmp(identifier_key(id), e->ellipsis)
                       : auxiliary(e, id, "...");
}

static int repeating(expansion_t *e, ast_node_t *tail) {
    return ast_is_pair(tail) && ellipsis(e, ast_car(tail)) && !literal(e, ast_car(tail));
}

static capture_t *capture(expansion_t *e, variable_t *v, unsigned depth) {
    capture_t *c = &v->root;
    for (unsigned i = 0; i < depth && i < v->depth; i++) c = &c->children[e->path[i]];
    return c;
}

// A repetition of length zero still supplies its shape to the template.
static void prepare(expansion_t *e, ast_node_t *p, unsigned depth, int register_vars, size_t length) {
    if (depth >= 128) fail(e, "macro repetition nesting limit exceeded");
    while (ast_is_pair(p)) {
        tick(e);
        ast_node_t *tail = ast_cdr(p);
        int repeated = repeating(e, tail);
        prepare(e, ast_car(p), depth + (register_vars && repeated), register_vars, length);
        p = repeated ? ast_cdr(tail) : tail;
    }
    if (p->type == AST_VECTOR) {
        prepare(e, vector_items(e, p), depth, register_vars, length);
        return;
    }
    if (!ast_is_symbol(p) || literal(e, p) || auxiliary(e, p, "_")) return;
    if (ellipsis(e, p)) fail(e, "misplaced pattern ellipsis");
    variable_t *v = variable(e, p);
    if (register_vars) {
        if (v) fail(e, "duplicate pattern variable");
        v = allocate(e, sizeof(*v));
        v->next = e->variables;
        v->pattern = p;
        v->depth = depth;
        e->variables = v;
    } else {
        capture_t *c = capture(e, v, depth);
        c->length = length;
        if (length) c->children = allocate(e, length * sizeof(*c->children));
    }
}

static int numeric_atom(ast_node_t *n) {
    return n->type == AST_FIXNUM || n->type == AST_FLONUM ||
           n->type == AST_RATIONAL || n->type == AST_NUMBER_TEXT;
}

static int atom_equal(ast_node_t *a, ast_node_t *b) {
    if (numeric_atom(a) && numeric_atom(b))
        return scm_eqv(scm_datum_value(a), scm_datum_value(b)) == SCM_TRUE;
    if (a->type != b->type) return 0;
    switch (a->type) {
        case AST_NIL: return 1;
        case AST_BOOLEAN: return a->value.boolean == b->value.boolean;
        case AST_CHAR: return a->value.character == b->value.character;
        case AST_BYTEVECTOR: return a->value.bytevector.length == b->value.bytevector.length &&
                                    (!a->value.bytevector.length ||
                                     !memcmp(a->value.bytevector.data, b->value.bytevector.data,
                                             a->value.bytevector.length));
        case AST_STRING: return a->value.string.length == b->value.string.length &&
                                !memcmp(a->value.string.data, b->value.string.data, a->value.string.length);
        default: return 0;
    }
}

static int match(expansion_t *e, ast_node_t *p, ast_node_t *input, unsigned depth) {
    while (ast_is_pair(p)) {
        tick(e);
        ast_node_t *element = ast_car(p), *tail = ast_cdr(p);
        if (repeating(e, tail)) {
            p = ast_cdr(tail);
            size_t available = pairs(input), suffix = pairs(p);
            if (available < suffix) return 0;
            size_t n = available - suffix;
            prepare(e, element, depth, 0, n);
            for (size_t i = 0; i < n; i++, input = ast_cdr(input)) {
                e->path[depth] = i;
                if (!match(e, element, ast_car(input), depth + 1)) return 0;
            }
        } else {
            if (!ast_is_pair(input) || !match(e, element, ast_car(input), depth)) return 0;
            input = ast_cdr(input);
            p = tail;
        }
    }
    if (p->type == AST_VECTOR)
        return input->type == AST_VECTOR && match(e, vector_items(e, p), vector_items(e, input), depth);
    if (!ast_is_symbol(p)) return atom_equal(p, input);
    ast_node_t *id = literal(e, p);
    if (id) return ast_is_symbol(input) && e->context.same_identifier(e->context.context, id, input);
    if (auxiliary(e, p, "_")) return 1;
    variable_t *v = variable(e, p);
    capture(e, v, depth)->datum = input;
    return 1;
}

static void repetition_length(expansion_t *e, ast_node_t *p, unsigned depth, size_t *n) {
    while (ast_is_pair(p)) {
        tick(e);
        repetition_length(e, ast_car(p), depth, n);
        p = ast_cdr(p);
    }
    if (p->type == AST_VECTOR) {
        for (size_t i = 0; i < p->value.vector.length; i++)
            repetition_length(e, p->value.vector.elements[i], depth, n);
        return;
    }
    if (!ast_is_symbol(p)) return;
    variable_t *v = variable(e, p);
    if (!v || depth >= v->depth) return;
    size_t count = capture(e, v, depth)->length;
    if (*n != SIZE_MAX && *n != count) fail(e, "inconsistent template repetition lengths");
    *n = count;
}

static ast_node_t *instantiate(expansion_t *e, ast_node_t *p, unsigned depth, int escaped);

static ast_node_t **append_expansion(expansion_t *e, ast_node_t **tail, ast_node_t *source,
                                     unsigned depth, unsigned repetitions, int escaped) {
    if (repetitions) {
        if (depth >= 127) fail(e, "template repetition nesting limit exceeded");
        size_t n = SIZE_MAX;
        repetition_length(e, ast_car(source), depth, &n);
        if (n == SIZE_MAX) fail(e, "template ellipsis needs a repeated pattern variable");
        for (size_t i = 0; i < n; i++) {
            e->path[depth] = i;
            tail = append_expansion(e, tail, source, depth + 1, repetitions - 1, escaped);
        }
        return tail;
    }
    ast_node_t *cell = allocate(e, sizeof(*cell));
    *cell = *source;
    cell->datum_label = NULL;
    cell->value.pair.car = instantiate(e, ast_car(source), depth, escaped);
    *tail = cell;
    return &cell->value.pair.cdr;
}

static ast_node_t *instantiate(expansion_t *e, ast_node_t *p, unsigned depth, int escaped) {
    ast_node_t *result = NULL, **tail = &result;
    if (!escaped && repeating(e,p)) {
        ast_node_t *body = ast_cdr(p);
        if (!ast_is_pair(body) || !ast_is_nil(ast_cdr(body))) fail(e, "invalid escaped ellipsis template");
        return instantiate(e, ast_car(body), depth, 1);
    }
    while (ast_is_pair(p)) {
        tick(e);
        ast_node_t *rest = ast_cdr(p);
        unsigned repetitions = 0;
        while (!escaped && repeating(e, rest)) { repetitions++; rest = ast_cdr(rest); }
        tail = append_expansion(e, tail, p, depth, repetitions, escaped);
        p = rest;
    }
    if (p->type == AST_VECTOR) {
        ast_node_t *items = instantiate(e, vector_items(e, p), depth, escaped);
        ast_node_t *v = allocate(e, sizeof(*v));
        *v = *p;
        v->datum_label = NULL;
        size_t n = pairs(items);
        v->value.vector.length = n;
        v->value.vector.elements = n ? allocate(e, n * sizeof(ast_node_t *)) : NULL;
        for (size_t i = 0; i < n; i++, items = ast_cdr(items))
            v->value.vector.elements[i] = ast_car(items);
        p = v;
    }
    if (ast_is_symbol(p)) {
        variable_t *v = variable(e, p);
        if (v) {
            if (depth < v->depth) fail(e, "missing ellipsis in template");
            p = capture(e, v, depth)->datum;
        } else {
            ast_node_t *id = allocate(e, sizeof(*id));
            *id = *p;
            const char *key = e->context.introduce(e->context.context, p);
            size_t size = strlen(key) + 1;
            char *owned = allocate(e, size);
            memcpy(owned, key, size);
            id->value.symbol.key = owned;
            p = id;
        }
    }
    *tail = p;
    return result;
}

ast_node_t *syntax_apply(syntax_storage_t *storage, syntax_context_t context,
                         ast_node_t *transformer, ast_node_t *input, const char **error) {
    expansion_t e = {.storage = storage, .context = context, .error = error};
    *error = syntax_validate(transformer);
    if (*error || setjmp(e.abort)) return NULL;
    ast_node_t *args = ast_cdr(transformer);
    if (ast_is_symbol(ast_car(args))) {
        e.ellipsis = identifier_key(ast_car(args));
        args = ast_cdr(args);
    }
    e.literals = ast_car(args);
    for (ast_node_t *rules = ast_cdr(args); ast_is_pair(rules); rules = ast_cdr(rules)) {
        ast_node_t *rule = ast_car(rules), *pattern = ast_cdr(ast_car(rule));
        e.variables = NULL;
        prepare(&e, pattern, 0, 1, 0);
        if (match(&e, pattern, ast_cdr(input), 0)) return instantiate(&e, ast_car(ast_cdr(rule)), 0, 0);
    }
    *error = "no matching syntax-rules clause";
    return NULL;
}
