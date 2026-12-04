#include "control.h"
#include "codegen.h"
#include "expansion_nodes.h"
#include "memory.h"
#include <stdlib.h>
#include <string.h>

typedef struct {
    macro_env_t *env;
    ast_node_t *nil, *lambda, *receive, *branch, *initialize, *uninitialized, *placeholder;
    ast_node_t **globals;
    size_t global_count;
} lowering_t;

static int named(ast_node_t *id, const char *name) {
    return ast_is_symbol(id) && !strcmp(identifier_key(id), name);
}

static int needs_control(ast_node_t *expr) {
    if (ast_is_symbol(expr)) {
        const char *id = identifier_key(expr);
        return codegen_uses_evaluator(id) || !strcmp(id, "lambda") || !strcmp(id, "case-lambda") ||
               !strcmp(id, "letrec") || !strcmp(id, "letrec*");
    }
    if (named(ast_car(expr), "quote")) return 0;
    if (named(ast_car(expr), "define") && ast_is_pair(ast_car(ast_cdr(expr)))) return 1;
    for (; ast_is_pair(expr); expr = ast_cdr(expr))
        if (needs_control(ast_car(expr))) return 1;
    return 0;
}

static ast_node_t *cell(lowering_t *c, ast_node_t *car, ast_node_t *cdr) {
    return macro_pair(c->env, car, car, cdr);
}

static ast_node_t *one(lowering_t *c, ast_node_t *x) { return cell(c, x, c->nil); }

static ast_node_t *temp(lowering_t *c) {
    return macro_temp(c->env, c->lambda);
}

static ast_node_t *procedure(lowering_t *c, ast_node_t *params, ast_node_t *body) {
    return cell(c, c->lambda, cell(c, params, one(c, body)));
}

static ast_node_t *expression(lowering_t *c, ast_node_t *expr);

// A tail call through call-with-values saves the remaining work as a Scheme
// closure. Each invocation of a saved continuation reuses this receiver.
static ast_node_t **receive(lowering_t *c, ast_node_t **out, ast_node_t *value, ast_node_t *params) {
    ast_node_t *body = one(c, c->placeholder);
    ast_node_t *receiver = cell(c, c->lambda, cell(c, params, body));
    ast_node_t *producer = procedure(c, c->nil, value);
    *out = cell(c, c->receive, cell(c, producer, one(c, receiver)));
    return &body->value.pair.car;
}

static ast_node_t *sequence(lowering_t *c, ast_node_t *forms) {
    ast_node_t *result = c->placeholder, **next = &result;
    for (; ast_is_pair(forms); forms = ast_cdr(forms)) {
        ast_node_t *value = expression(c, ast_car(forms));
        if (ast_is_nil(ast_cdr(forms))) *next = value;
        else next = receive(c, next, value, temp(c));
    }
    return result;
}

static int variable(lowering_t *c, ast_node_t *id) {
    if (!ast_is_symbol(id)) return 0;
    const char *key = identifier_key(id);
    if (!strncmp(key, "\xffv", 2) && strcmp(key, "\xffvalues-call")) return 1;
    for (size_t i = 0; i < c->global_count; i++)
        if (!strcmp(key, identifier_key(c->globals[i]))) return 1;
    return 0;
}

static ast_node_t *application(lowering_t *c, ast_node_t *expr) {
    ast_node_t *result = NULL, **next = &result;
    ast_node_t *call = c->nil, **operand = &call;
    for (ast_node_t *p = expr; ast_is_pair(p); p = ast_cdr(p)) {
        ast_node_t *value = ast_car(p);
        if (named(ast_car(value), "lambda") || named(ast_car(value), "case-lambda")) {
            value = expression(c, value);
        } else if ((ast_is_pair(value) && !named(ast_car(value), "quote")) ||
                   (variable(c, value) && ast_is_pair(ast_cdr(p)))) {
            ast_node_t *id = temp(c);
            next = receive(c, next, expression(c, value), one(c, id));
            value = id;
        }
        *operand = cell(c, value, c->nil);
        operand = &(*operand)->value.pair.cdr;
    }
    *next = call;
    return result;
}

static ast_node_t *bindings(lowering_t *c, ast_node_t *op, ast_node_t *args) {
    ast_node_t *specs = ast_car(args), *forms = ast_cdr(args);
    ast_node_t *result = NULL, **next = &result;
    ast_node_t *names = c->nil, **name_tail = &names, *sets = c->nil, **set_tail = &sets;
    int recursive = named(op, "letrec") || named(op, "letrec*");
    int sequential = named(op, "let*") || named(op, "letrec*");
    for (; ast_is_pair(specs); specs = ast_cdr(specs)) {
        ast_node_t *spec = ast_car(specs), *id = ast_car(spec);
        ast_node_t *value = expression(c, ast_car(ast_cdr(spec)));
        ast_node_t *target = recursive ? temp(c) : id;
        next = receive(c, next, value, one(c, target));
        if (recursive) {
            *name_tail = cell(c, cell(c, id, one(c, c->uninitialized)), c->nil);
            name_tail = &(*name_tail)->value.pair.cdr;
            ast_node_t *set = cell(c, c->initialize, cell(c, id, one(c, target)));
            if (sequential) next = receive(c, next, set, temp(c));
            else {
                *set_tail = cell(c, set, c->nil);
                set_tail = &(*set_tail)->value.pair.cdr;
            }
        }
    }
    *set_tail = forms;
    *next = sequence(c, sets);
    if (recursive) return cell(c, op, cell(c, names, one(c, result)));
    return result;
}

static ast_node_t *logic(lowering_t *c, ast_node_t *op, ast_node_t *args) {
    if (!ast_is_pair(args)) return cell(c, op, args);
    ast_node_t *result = NULL, **next = &result;
    while (ast_is_pair(ast_cdr(args))) {
        ast_node_t *id = temp(c);
        next = receive(c, next, expression(c, ast_car(args)), one(c, id));
        ast_node_t *yes = one(c, id), *no = one(c, id);
        yes->value.pair.cdr = no;
        *next = cell(c, c->branch, cell(c, id, yes));
        next = named(op, "and") ? &yes->value.pair.car : &no->value.pair.car;
        args = ast_cdr(args);
    }
    *next = expression(c, ast_car(args));
    return result;
}

static ast_node_t *expression(lowering_t *c, ast_node_t *expr) {
    if (!ast_is_pair(expr)) return expr;
    ast_node_t *op = ast_car(expr), *args = ast_cdr(expr);
    if (named(op, "quote")) return expr;
    if (named(op, "lambda"))
        return procedure(c, ast_car(args), sequence(c, ast_cdr(args)));
    if (named(op, "case-lambda")) {
        ast_node_t *clauses = c->nil, **tail = &clauses;
        for (; ast_is_pair(args); args = ast_cdr(args)) {
            ast_node_t *clause = ast_car(args);
            *tail = cell(c, cell(c, ast_car(clause), one(c, sequence(c, ast_cdr(clause)))), c->nil);
            tail = &(*tail)->value.pair.cdr;
        }
        return cell(c, op, clauses);
    }
    if (named(op, "if") || named(op, "set!") || named(op, "\xffinit!")) {
        int assign = !named(op, "if");
        ast_node_t *id = temp(c), *result;
        ast_node_t *tail = ast_cdr(args);
        ast_node_t **out = receive(c, &result, expression(c, assign ? ast_car(tail) : ast_car(args)), one(c, id));
        if (assign) *out = cell(c, op, cell(c, ast_car(args), one(c, id)));
        else {
            ast_node_t *other = ast_cdr(tail);
            ast_node_t *alternate = ast_is_pair(other) ? one(c, expression(c, ast_car(other))) : c->nil;
            *out = cell(c, op, cell(c, id, cell(c, expression(c, ast_car(tail)), alternate)));
        }
        return result;
    }
    if (named(op, "begin")) return sequence(c, args);
    if (named(op, "and") || named(op, "or")) return logic(c, op, args);
    if (named(op, "let") || named(op, "let*") || named(op, "letrec") || named(op, "letrec*"))
        return bindings(c, op, args);
    return application(c, expr);
}

ast_node_t **lower_control(macro_env_t *env, ast_node_t **forms, size_t *count) {
    size_t i = 0;
    while (i < *count && !needs_control(forms[i])) i++;
    if (i == *count) return forms;
    ast_node_t *source = forms[i];
    lowering_t c = {.env = env, .nil = macro_node(env, source),
                    .lambda = macro_keyword(env, source, "lambda"),
                    .receive = macro_keyword(env, source, "\xffvalues-call"),
                    .branch = macro_keyword(env, source, "if"), .initialize = macro_keyword(env, source, "\xffinit!"),
                    .uninitialized = macro_keyword(env, source, "\xffuninitialized"),
                    .placeholder = macro_node(env, source)};
    c.nil->type = AST_NIL;
    c.placeholder->type = AST_BOOLEAN;
    ast_node_t **program = compiler_zalloc((2 * *count + 1) * sizeof(*program));
    c.globals = compiler_zalloc((*count + 1) * sizeof(*c.globals));
    ast_node_t *body = c.nil, **tail = &body;
    for (i = 0; i < *count; i++) {
        ast_node_t *form = forms[i];
        if (named(ast_car(form), "define")) {
            ast_node_t *args = ast_cdr(form), *id = ast_car(args), *rhs = ast_cdr(args);
            if (ast_is_pair(id)) {
                rhs = one(&c, cell(&c, c.lambda, cell(&c, ast_cdr(id), rhs)));
                id = ast_car(id);
            }
            program[c.global_count] = cell(&c, ast_car(form), cell(&c, id, one(&c, c.uninitialized)));
            c.globals[c.global_count++] = id;
            form = cell(&c, c.initialize, cell(&c, id, rhs));
        }
        *tail = cell(&c, form, c.nil);
        tail = &(*tail)->value.pair.cdr;
    }
    /* Top-level forms share global locations. Naming each succeeding step keeps
       long source files shallow even when a continuation can reenter a form. */
    size_t emitted = c.global_count;
    ast_node_t *first = temp(&c), *step = first;
    ast_node_t *define = macro_keyword(env, source, "define");
    for (; ast_is_pair(body); body = ast_cdr(body)) {
        ast_node_t *value = expression(&c, ast_car(body)), *next = NULL;
        if (ast_is_pair(ast_cdr(body))) {
            next = temp(&c);
            ast_node_t *sequence;
            ast_node_t **rest = receive(&c, &sequence, value, temp(&c));
            *rest = one(&c, next);
            value = sequence;
        }
        program[emitted++] = cell(&c, define, cell(&c, step, one(&c, procedure(&c, c.nil, value))));
        step = next;
    }
    program[emitted++] = cell(&c, macro_keyword(env, source, "\xff%run-control"), one(&c, first));
    *count = emitted;
    free(c.globals);
    free(forms);
    return program;
}
