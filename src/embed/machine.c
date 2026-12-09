#include "internal.h"
#include "compiler/features.h"
#include "runtime/prims.h"
#include "runtime/promise.h"
#include <stdlib.h>
#include <string.h>

/* The machine owns the pending Scheme work up to one C invocation. Its stack
   is mutable. A captured continuation owns a separate, traced copy. */
typedef enum {
    INTERPRETED,
    CASE_LAMBDA,
    EVAL_DATUM,
    LOAD_FILE,
    CALL_PORT, RUN_COMPILED,
    APPLY,
    CALL_CC,
    RESUME,
    CALL_VALUES,
    WIND,
    HANDLE,
    RAISE,
    RAISE_CONTINUABLE,
    ERROR_PROC,
    MAKE_PARAMETER, BIND_PARAMETERS,
    PARAMETER,
    GUARD_HANDLER,
    MAP,
    FOR_EACH,
    VECTOR_MAP,
    VECTOR_EACH,
    STRING_MAP,
    STRING_EACH,
    MEMBER,
    ASSOC,
    FORCE
} operation_t;
typedef struct snapshot snapshot_t;
typedef struct {
    pscm_vm *vm;
    operation_t op;
    environment_t *env;
    form_t *form;
    ast_node_t *parameters, *body;
    snapshot_t *snapshot;
    scm_val converter, initial;
} callable_t;

typedef struct {
    size_t count;
    scm_val values[SCM_HANDLER_LIMIT];
} handlers_t;

typedef struct dynamic_extent {
    struct dynamic_extent *parent;
    scm_val before, after;
    scm_val parameters; /* list of (parameter . converted value) */
    handlers_t handlers;
    scm_val ports[3];
} extent_t;

typedef enum {
    TOPLEVEL,
    SEQUENCE,
    BODY_FORM,
    BRANCH,
    SHORT_CIRCUIT,
    ARGUMENTS,
    ASSIGN,
    SCOPE,
    BIND,
    PRODUCED,
    ENTER_WIND,
    LEAVE_EXTENT,
    RETURN_VALUE, COMPILED_RETURN,
    SECONDARY,
    CONVERTED,
    PARAM_NAME,
    PARAM_VALUE,
    PARAM_CONVERTED, COMPILED_PARAM_CONVERTED,
    TRANSFER,
    REENTER,
    GUARD_CLAUSES,
    RERAISE,
    COND_TEST, CASE_KEY,
    ARROW,
    MAPPED,
    VECTOR_RESULT,
    STRING_RESULT,
    SEARCHED,
    FORCED, CLOSE_AFTER_CALL
} frame_kind_t;
typedef enum { LET, LET_STAR, LETREC, LETREC_STAR, LET_VALUES, LET_STAR_VALUES } binding_mode_t;

typedef struct pending {
    struct pending *next;
    ast_node_t *formal;
    scm_val value;
    int shared;
} pending_t;

typedef struct {
    pscm_vm *vm;
    size_t count;
    form_t *items[];
} submission_t;

typedef struct {
    pscm_vm *vm;
    form_t *forms;
} loaded_source_t;

static void dispose_loaded(void *data) {
    loaded_source_t *owner = data;
    while (owner->forms) {
        form_t *form = owner->forms;
        owner->forms = form->next;
        pscm_release_form(owner->vm, form);
    }
}

static void dispose_submission(void *data) {
    submission_t *sources = data;
    for (size_t i = 0; i < sources->count; i++)
        pscm_release_form(sources->vm, sources->items[i]);
}

typedef struct {
    frame_kind_t kind;
    form_t *form;
    environment_t *env;
    ast_node_t *rest, *body;
    environment_t *local;
    pending_t *pending;
    extent_t *extent;
    snapshot_t *target;
    submission_t *submission;
    size_t next_form;
    int flag;
    scm_val accumulated;
    size_t count;
    scm_val args[ARGUMENT_LIMIT + 1]; /* operator followed by evaluated arguments */
} frame_t;

struct snapshot {
    pscm_vm *vm;
    uint64_t barrier;
    extent_t *extent;
    handlers_t handlers;
    size_t count;
    frame_t frames[];
};

typedef enum { EVAL, INVOKE, RETURN, COMPILED_STEP } action_t;
typedef struct {
    pscm_vm *vm;
    frame_t *frames;
    size_t count, capacity;
    action_t action;
    form_t *source;
    ast_node_t *body;
    form_t *form;
    environment_t *env;
    ast_node_t *node;
    scm_val value, proc, args[ARGUMENT_LIMIT];
    size_t argc;
    callable_t *direct;
    int recovering;
    int compiled_program;
    scm_val condition;
    const char *diagnostic;
    extent_t *base;
    handlers_t initial_handlers;
} machine_t;

static scm_val run(machine_t *m);
static void submit(machine_t *m, form_t *forms);
static scm_val call_vm_proc(void *data, size_t argc, const scm_val *argv);

static handlers_t handlers(void) {
    handlers_t h = {0};
    h.count = (size_t)scm_control()->handler_count;
    memcpy(h.values, scm_control()->handlers, h.count * sizeof(scm_val));
    return h;
}

static void restore_handlers(const handlers_t *h) {
    scm_control()->handler_count = (int)h->count;
    memcpy(scm_control()->handlers, h->values, h->count * sizeof(scm_val));
}

static void trace_handlers(scm_marker_t *marker, const handlers_t *h) {
    for (size_t i = 0; i < h->count; i++)
        scm_mark_value(marker, h->values[i]);
}

static void capture_env(environment_t *env) {
    for (; env && !env->captured; env = env->parent)
        env->captured = 1;
}

static void trace_callable(scm_marker_t *marker, void *data) {
    callable_t *p = data;
    scm_mark_pointer(marker, p->env);
    scm_mark_pointer(marker, p->snapshot);
    scm_mark_value(marker, p->initial);
    scm_mark_value(marker, p->converter);
}

static void dispose_callable(void *data) {
    callable_t *p = data;
    if (p->form) pscm_release_form(p->vm, p->form);
}

static scm_val make_callable(callable_t p) {
    callable_t *data = scm_session_object(sizeof(p), trace_callable, dispose_callable);
    *data = p;
    if (p.form) p.form->owners++;
    capture_env(p.env);
    return pscm_managed_procedure(call_vm_proc, data);
}

static callable_t *as_callable(scm_val proc) {
    if (!scm_is_closure(proc)) return NULL;
    scm_closure_t *c = scm_to_ptr(proc);
    return c->array_proc == call_vm_proc ? c->array_data : NULL;
}

int pscm_is_machine_procedure(scm_val procedure) {
    return as_callable(procedure) != NULL;
}

static void use_form(machine_t *m, form_t *form) {
    if (form != m->form) {
        if (form) form->owners++;
        if (m->form) pscm_release_form(m->vm, m->form);
        m->form = form;
    }
    m->vm->current_form = form;
}

static void reserve(machine_t *m, size_t n) {
    if (n <= m->capacity) return;
    size_t capacity = m->capacity ? 2 * m->capacity : 8;
    if (capacity < n) capacity = n;
    frame_t *frames = scm_session_alloc(capacity * sizeof(*frames));
    if (m->frames) {
        memcpy(frames, m->frames, m->count * sizeof(*frames));
        scm_session_free(m->frames);
    }
    m->capacity = capacity;
    m->frames = frames;
}

static frame_t *push(machine_t *m, frame_kind_t kind) {
    reserve(m, m->count + 1);
    frame_t *f = &m->frames[m->count++];
    *f = (frame_t){.kind = kind, .form = m->form, .env = m->env};
    if (f->form) f->form->owners++;
    return f;
}

static void pop(machine_t *m) {
    frame_t *f = &m->frames[--m->count];
    if (f->form) pscm_release_form(m->vm, f->form);
}

static void eval(machine_t *m, environment_t *env, ast_node_t *node) {
    m->env = env;
    m->node = node;
    m->action = EVAL;
}

static void deliver(machine_t *m, scm_val result) {
    m->value = result;
    m->action = RETURN;
}

static void apply(machine_t *m, scm_val proc, size_t argc, const scm_val *argv) {
    if (argc > ARGUMENT_LIMIT) scm_runtime_error("too many procedure arguments");
    if (argc) memmove(m->args, argv, argc * sizeof(scm_val));
    m->proc = proc;
    m->argc = argc;
    m->action = INVOKE;
}

static void sequence(machine_t *m, environment_t *env, ast_node_t *body) {
    if (ast_is_nil(body)) {
        deliver(m, SCM_VOID);
        return;
    }
    if (!ast_is_nil(ast_cdr(body))) {
        frame_t *f = push(m, SEQUENCE);
        f->env = env;
        f->rest = ast_cdr(body);
    }
    eval(m, env, ast_car(body));
}

static void scope(machine_t *m, environment_t *env, environment_t *parent) {
    frame_t *f = push(m, SCOPE);
    f->local = env;
    f->env = parent;
}

static void release_scope(frame_t *f) {
    for (environment_t *env = f->local; env != f->env;) {
        environment_t *parent = env->parent;
        pscm_release_environment(env);
        env = parent;
    }
}

static void drop_tail_scopes(machine_t *m) {
    while (m->count && m->frames[m->count - 1].kind == SCOPE) {
        release_scope(&m->frames[m->count - 1]);
        pop(m);
    }
    m->env = NULL;
}

static void tick(pscm_vm *vm) {
    if (vm->steps >= vm->budget) {
        vm->interrupted = 1;
        scm_runtime_error("Scheme execution step limit exceeded");
    }
    if (vm->interrupt && vm->interrupt(vm->interrupt_context)) {
        vm->interrupted = 1;
        scm_runtime_error("Scheme evaluation interrupted");
    }
    vm->steps++;
}

static void validate_formals(ast_node_t *params, ast_node_t *source) {
    for (ast_node_t *p = params; !ast_is_nil(p); p = ast_cdr(p)) {
        ast_node_t *id = ast_is_pair(p) ? ast_car(p) : p;
        if (!ast_is_symbol(id)) pscm_eval_error(source, "expected parameter name");
        for (ast_node_t *prior = params; prior != p; prior = ast_cdr(prior))
            if (!strcmp(identifier_key(ast_car(prior)), identifier_key(id)))
                pscm_eval_error(id, "duplicate formal parameter");
        if (ast_is_symbol(p)) break;
    }
}

static scm_val procedure(machine_t *m, ast_node_t *params, ast_node_t *body) {
    validate_formals(params, m->node);
    if (!pscm_form_length(body, m->node)) pscm_eval_error(m->node, "procedure requires a body");
    return make_callable((callable_t){
        .vm = m->vm, .op = INTERPRETED, .env = m->env, .form = m->form, .parameters = params, .body = body});
}

static void bind_args(environment_t *env, ast_node_t *params, size_t argc, const scm_val *argv) {
    size_t i = 0;
    for (; ast_is_pair(params); params = ast_cdr(params)) {
        if (i == argc) scm_runtime_error("too few arguments for formals");
        pscm_define(env, identifier_key(ast_car(params)), argv[i++]);
    }
    if (ast_is_symbol(params)) {
        scm_val list = SCM_NIL;
        while (argc > i)
            list = scm_cons(argv[--argc], list);
        pscm_define(env, identifier_key(params), list);
    } else if (i != argc)
        scm_runtime_error("too many arguments for formals");
}

static void bind_result(environment_t *env, ast_node_t *formal, scm_val v, binding_mode_t mode) {
    if (mode == LET_VALUES || mode == LET_STAR_VALUES) {
        size_t n = scm_values_count(v);
        scm_val values[SCM_VALUES_MAX];
        for (size_t i = 0; i < n; i++)
            scm_values_ref(v, i, &values[i]);
        bind_args(env, formal, n, values);
    } else {
        if (scm_values_count(v) != 1) pscm_eval_error(formal, "initializer requires one value");
        pscm_define(env, identifier_key(formal), v);
    }
}

static void trace_pending(scm_marker_t *mark, void *data) {
    pending_t *p = data;
    scm_mark_value(mark, p->value);
    scm_mark_pointer(mark, p->next);
}

typedef struct body_step {
    struct body_step *previous;
    environment_t *env;
    form_t *form;
    ast_node_t *node;
    frame_kind_t kind;
} body_step_t;

typedef struct {
    machine_t *machine;
    body_step_t first, *last;
    int has_definitions;
} body_plan_t;

static void defer_body_step(body_plan_t *plan, environment_t *env, ast_node_t *node, frame_kind_t kind) {
    body_step_t *step = plan->last ? scm_session_alloc(sizeof(*step)) : &plan->first;
    *step = (body_step_t){plan->last, env, plan->machine->form, node, kind};
    plan->last = step;
}

static binding_t *operator_binding(environment_t *env, ast_node_t *head) {
    binding_t *op = ast_is_symbol(head) ? pscm_find_binding(env, identifier_key(head)) : NULL;
    return op && op->origin ? op->origin : op;
}

static void define_syntax(machine_t *m, environment_t *env, ast_node_t *node, ast_node_t *args) {
    ast_node_t *name = ast_car(args);
    if (pscm_form_length(args, node) != 2 || !ast_is_symbol(name))
        pscm_eval_error(node, "define-syntax expects a name and a transformer");
    pscm_install_transformer(m->vm, pscm_definition_scope(env, identifier_key(name)), env, name,
                             ast_car(ast_cdr(args)));
}

static int prepare_body_list(body_plan_t *plan, environment_t *env, ast_node_t *forms, unsigned depth);
static int prepare_body_include(body_plan_t *plan, environment_t *env, ast_node_t *node,
                                int fold_case, unsigned depth);

// Expand only enough to discover the leading definitions. Save each initializer
// with its own syntax and lexical environment for evaluation in source order.
static int prepare_body_form(body_plan_t *plan, environment_t *env, ast_node_t *node, unsigned depth) {
    machine_t *m = plan->machine;
    binding_t *op = operator_binding(env, ast_car(node));
    while (op && op->transformer) {
        tick(m->vm);
        pscm_form_length(ast_cdr(node), node);
        environment_t *expanded_env;
        form_t *owner;
        node = pscm_expand_transformer(m->vm, env, op->transformer, node, &owner, &expanded_env);
        use_form(m, owner);
        pscm_release_form(m->vm, owner);
        scope(m, expanded_env, env);
        env = expanded_env;
        op = operator_binding(env, ast_car(node));
    }
    const char *k = op ? op->syntax : NULL;
    ast_node_t *args = ast_cdr(node);
    if (k && (!strcmp(k, "include") || !strcmp(k, "include-ci")))
        return prepare_body_include(plan, env, node, !strcmp(k, "include-ci"), depth);
    if (k && (!strcmp(k, "begin") || !strcmp(k, "cond-expand"))) {
        tick(m->vm);
        if (depth >= DEPTH_LIMIT) pscm_eval_error(node, "nested body forms exceed depth limit");
        pscm_form_length(args, node);
        if (!strcmp(k, "cond-expand")) {
            const char *error;
            args = select_features(args, pscm_vm_library_available, m->vm, &error);
            if (error) pscm_eval_error(node, error);
        }
        return prepare_body_list(plan, env, args, depth + 1);
    }
    if (!k || strncmp(k, "define", 6)) {
        defer_body_step(plan, env, node, BODY_FORM);
        return 0;
    }

    tick(m->vm);
    plan->has_definitions = 1;
    pscm_form_length(args, node);
    ast_node_t *target = ast_car(args);
    if (!strcmp(k, "define-syntax")) {
        pscm_reserve_definition(env, target, node);
        define_syntax(m, env, node, args);
        return 1;
    }
    if (!strcmp(k, "define-values")) {
        if (!target) pscm_eval_error(node, "define-values expects formals");
        validate_formals(target, node);
        while (ast_is_pair(target)) {
            pscm_reserve_definition(env, ast_car(target), node);
            target = ast_cdr(target);
        }
        if (ast_is_symbol(target)) pscm_reserve_definition(env, target, node);
    } else if (!strcmp(k, "define-record-type")) {
        ast_node_t *constructor = ast_cdr(args), *predicate = ast_cdr(constructor);
        pscm_reserve_definition(env, target, node);
        pscm_reserve_definition(env, ast_car(ast_car(constructor)), node);
        pscm_reserve_definition(env, ast_car(predicate), node);
        for (ast_node_t *it = ast_cdr(predicate); ast_is_pair(it); it = ast_cdr(it))
            for (ast_node_t *ids = ast_cdr(ast_car(it)); ast_is_pair(ids); ids = ast_cdr(ids))
                pscm_reserve_definition(env, ast_car(ids), node);
    } else {
        pscm_reserve_definition(env, ast_is_pair(target) ? ast_car(target) : target, node);
    }
    defer_body_step(plan, env, node, BODY_FORM);
    return 1;
}

static int prepare_body_list(body_plan_t *plan, environment_t *env, ast_node_t *forms, unsigned depth) {
    form_t *source = plan->machine->form;
    while (ast_is_pair(forms)) {
        int definition = prepare_body_form(plan, env, ast_car(forms), depth);
        use_form(plan->machine, source);
        forms = ast_cdr(forms);
        if (!definition) {
            if (ast_is_pair(forms)) defer_body_step(plan, env, forms, SEQUENCE);
            return 0;
        }
    }
    return 1;
}

static int prepare_body_include(body_plan_t *plan, environment_t *env, ast_node_t *node,
                                int fold_case, unsigned depth) {
    machine_t *m = plan->machine;
    ast_node_t *paths = ast_cdr(node);
    if (!pscm_form_length(paths, node)) pscm_eval_error(node, "include expects at least one path");
    if (++m->vm->import_depth > 32 || depth >= DEPTH_LIMIT) pscm_eval_error(node, "include depth exceeded");
    form_t *caller = m->form;
    int definitions = 1;
    for (; ast_is_pair(paths); paths = ast_cdr(paths)) {
        loaded_source_t *file = scm_session_object(sizeof(*file), NULL, dispose_loaded);
        file->vm = m->vm;
        file->forms = pscm_include_forms(m->vm, ast_car(paths), fold_case);
        for (form_t *form = file->forms; form; form = form->next) {
            tick(m->vm);
            use_form(m, form);
            // The included AST owns its filename. Hold it in a frame until
            // its deferred forms have run, including across continuation capture.
            scope(m, env, env);
            if (definitions) definitions = prepare_body_form(plan, env, form->node, depth + 1);
            else defer_body_step(plan, env, form->node, BODY_FORM);
        }
        use_form(m, caller);
        scm_session_free(file);
    }
    m->vm->import_depth--;
    return definitions;
}

static void binding_body(machine_t *m, environment_t *outer, environment_t *local, ast_node_t *body) {
    // Internal definitions have the body's region. Initializers and macro
    // transformers may already close over locations in the enclosing scope.
    environment_t *definitions = pscm_make_environment(local);
    scope(m, definitions, outer);
    size_t expansions = m->count;
    body_plan_t plan = {.machine = m};
    prepare_body_list(&plan, definitions, body, 0);
    if (plan.has_definitions) {
        // A generator can refer to a definition-site variable declared by a
        // later sibling. Resolve free template identifiers after all names exist.
        for (size_t i = expansions; i < m->count; i++) {
            frame_t *f = &m->frames[i];
            if (f->local != f->env) pscm_refresh_template_bindings(f->local);
        }
    }
    if (!plan.last) {
        deliver(m, SCM_VOID);
        return;
    }
    while (plan.last != &plan.first) {
        body_step_t *step = plan.last;
        use_form(m, step->form);
        frame_t *f = push(m, step->kind);
        f->env = step->env;
        f->rest = step->node;
        plan.last = step->previous;
        scm_session_free(step);
    }
    use_form(m, plan.first.form);
    eval(m, plan.first.env, plan.first.node);
}

static void start_bind(machine_t *m, ast_node_t *args, binding_mode_t mode) {
    ast_node_t *specs = ast_car(args), *body = ast_cdr(args);
    pscm_form_length(specs, m->node);
    environment_t *local = pscm_make_environment(m->env);
    for (ast_node_t *p = specs; ast_is_pair(p); p = ast_cdr(p)) {
        ast_node_t *spec = ast_car(p);
        if (pscm_form_length(spec, m->node) != 2) pscm_eval_error(spec, "expected binding and initializer");
        ast_node_t *formal = ast_car(spec);
        if (mode == LET_VALUES || mode == LET_STAR_VALUES)
            validate_formals(formal, spec);
        else if (!ast_is_symbol(formal))
            pscm_eval_error(spec, "expected binding name");
        if (mode == LETREC || mode == LETREC_STAR)
            pscm_define(local, identifier_key(formal), SCM_VOID)->uninitialized = 1;
    }
    if (ast_is_nil(specs)) {
        binding_body(m, m->env, local, body);
        return;
    }
    frame_t *f = push(m, BIND);
    f->local = local;
    f->flag = mode;
    f->rest = specs;
    f->body = body;
    eval(m, mode == LETREC || mode == LETREC_STAR ? local : m->env, ast_car(ast_cdr(ast_car(specs))));
}

static void resume_bind(machine_t *m, frame_t *f) {
    binding_mode_t mode = (binding_mode_t)f->flag;
    ast_node_t *formal = ast_car(ast_car(f->rest));
    int sequential = mode == LET_STAR || mode == LET_STAR_VALUES || mode == LETREC_STAR;
    if (sequential) {
        if (mode != LETREC_STAR) f->local = pscm_make_environment(f->local);
        bind_result(f->local, formal, m->value, mode);
    } else {
        pending_t *p = scm_session_object(sizeof(*p), trace_pending, NULL);
        *p = (pending_t){f->pending, formal, m->value, 0};
        f->pending = p;
    }
    f->rest = ast_cdr(f->rest);
    if (ast_is_pair(f->rest)) {
        eval(m, sequential || mode == LETREC ? f->local : f->env, ast_car(ast_cdr(ast_car(f->rest))));
        return;
    }
    environment_t *outer = f->env, *local = f->local;
    if (mode == LET || mode == LET_VALUES) {
        // A replay of this initializer must bind its result in fresh locations.
        local = pscm_make_environment(outer);
        pscm_release_environment(f->local);
    }
    for (pending_t *p = f->pending; p;) {
        pending_t *next = p->next;
        bind_result(local, p->formal, p->value, mode);
        if (!p->shared) scm_session_free(p);
        p = next;
    }
    ast_node_t *body = f->body;
    pop(m);
    binding_body(m, outer, local, body);
}

static void logic(machine_t *m, ast_node_t *args, int conjunction) {
    if (ast_is_nil(args)) {
        deliver(m, conjunction ? SCM_TRUE : SCM_FALSE);
        return;
    }
    if (ast_is_pair(ast_cdr(args))) {
        frame_t *f = push(m, SHORT_CIRCUIT);
        f->flag = conjunction;
        f->rest = ast_cdr(args);
    }
    eval(m, m->env, ast_car(args));
}

static void start_guard(machine_t *m, ast_node_t *args);

static int auxiliary(environment_t *env, ast_node_t *node, const char *name) {
    if (!ast_is_symbol(node)) return 0;
    binding_t *b = pscm_find_binding(env, identifier_key(node));
    if (b && b->origin) b = b->origin;
    return b && b->syntax && !strcmp(b->syntax, name);
}

static void clauses(machine_t *m, ast_node_t *rest, scm_val retry, scm_val object) {
    if (ast_is_nil(rest)) {
        if (retry)
            apply(m, retry, 1, &object);
        else
            deliver(m, SCM_VOID);
        return;
    }
    ast_node_t *clause = ast_car(rest);
    if (!pscm_form_length(clause, clause)) pscm_eval_error(clause, "empty cond clause");
    ast_node_t *test = ast_car(clause), *body = ast_cdr(clause);
    if (auxiliary(m->env, test, "else")) {
        if (!ast_is_nil(ast_cdr(rest)) || ast_is_nil(body)) pscm_eval_error(clause, "invalid else clause");
        sequence(m, m->env, body);
    } else {
        frame_t *f = push(m, COND_TEST);
        f->body = body;
        f->rest = ast_cdr(rest);
        f->args[f->count++] = retry;
        f->args[f->count++] = object;
        eval(m, m->env, test);
    }
}

static void case_clauses(machine_t *m, ast_node_t *rest) {
    scm_val key = m->value;
    if (scm_values_count(key) != 1) pscm_eval_error(rest, "case key requires one value");
    for (; ast_is_pair(rest); rest = ast_cdr(rest)) {
        tick(m->vm);
        ast_node_t *clause = ast_car(rest);
        if (!pscm_form_length(clause, clause)) pscm_eval_error(clause, "empty case clause");
        ast_node_t *datums = ast_car(clause), *body = ast_cdr(clause);
        int matched = auxiliary(m->env, datums, "else");
        if (matched) {
            if (!ast_is_nil(ast_cdr(rest))) pscm_eval_error(clause, "case else clause must be last");
        } else {
            pscm_form_length(datums, clause);
            for (; ast_is_pair(datums); datums = ast_cdr(datums)) {
                if (scm_eqv(key, scm_datum_value(ast_car(datums))) == SCM_TRUE) {
                    matched = 1;
                    break;
                }
            }
        }
        if (!matched) continue;
        if (ast_is_pair(body) && auxiliary(m->env, ast_car(body), "=>")) {
            if (pscm_form_length(body, clause) != 2) pscm_eval_error(clause, "case => expects one recipient");
            frame_t *f = push(m, ARROW);
            f->args[f->count++] = key;
            eval(m, m->env, ast_car(ast_cdr(body)));
        } else {
            sequence(m, m->env, body);
        }
        return;
    }
    deliver(m, SCM_VOID);
}

static void parameters(machine_t *m, ast_node_t *args);
static void evaluate(machine_t *m) {
    tick(m->vm);
    ast_node_t *node = ast_syntax_node(m->node);
    if (node->type == AST_LABEL || node->type == AST_REFERENCE) {
        ast_node_t *target = ast_label_target(node);
        if (ast_is_pair(target))
            pscm_eval_error(node, "labelled compound expressions require quotation");
        if (ast_is_symbol(target))
            node = target;
    }
    if (ast_is_symbol(node)) {
        binding_t *b = pscm_find_binding(m->env, identifier_key(node));
        if (!b)
            scm_runtime_error("%s:%d:%d: unbound variable %s", node->filename ? node->filename : "<source>",
                              node->line, node->column, symbol_name(node));
        if (b->origin)
            b = b->origin;
        if (b->syntax || b->transformer)
            pscm_eval_error(node, "expected a value, found syntax");
        if (b->uninitialized)
            pscm_eval_error(node, "reference to uninitialized recursive binding");
        deliver(m, b->compiled_slot ? scm_initialized(*b->compiled_slot) : b->value);
        return;
    }
    if (!ast_is_pair(node)) {
        deliver(m, scm_datum_value(node));
        return;
    }
    ast_node_t *head = ast_car(node), *args = ast_cdr(node);
    size_t n = pscm_form_length(args, node);
    binding_t *op = operator_binding(m->env, head);
    if (op && op->syntax && !strcmp(op->syntax, "let") && n && ast_is_symbol(ast_car(args)))
        op = pscm_find_binding(m->vm->builtins, "%named-let");
    if (op && op->transformer) {
        form_t *owner;
        environment_t *expanded_env;
        ast_node_t *expanded =
            pscm_expand_transformer(m->vm, m->env, op->transformer, node, &owner, &expanded_env);
        use_form(m, owner);
        pscm_release_form(m->vm, owner);
        scope(m, expanded_env, m->env);
        eval(m, expanded_env, expanded);
        return;
    }
    const char *k = op ? op->syntax : NULL;
    if (k && !strncmp(k, "define", 6) && pscm_definition_scope(m->env, NULL)->immutable)
        pscm_eval_error(node, "cannot define in an immutable environment");
    if (!k) {
        if (n > ARGUMENT_LIMIT)
            pscm_eval_error(node, "too many arguments");
        frame_t *f = push(m, ARGUMENTS);
        f->rest = args;
        eval(m, m->env, head);
    } else if (!strcmp(k, "case")) {
        if (!n) pscm_eval_error(node, "case expects a key");
        push(m, CASE_KEY)->rest = ast_cdr(args);
        eval(m, m->env, ast_car(args));
    } else if (!strcmp(k, "quote")) {
        if (n != 1)
            pscm_eval_error(node, "quote expects one datum");
        deliver(m, scm_datum_value(ast_car(args)));
    } else if (!strcmp(k, "if")) {
        if (n < 2 || n > 3)
            pscm_eval_error(node, "if expects two or three operands");
        push(m, BRANCH)->rest = ast_cdr(args);
        eval(m, m->env, ast_car(args));
    } else if (!strcmp(k, "begin"))
        sequence(m, m->env, args);
    else if (!strcmp(k, "and") || !strcmp(k, "or"))
        logic(m, args, !strcmp(k, "and"));
    else if (!strcmp(k, "case-lambda")) {
        for (ast_node_t *it = args; ast_is_pair(it); it = ast_cdr(it)) {
            ast_node_t *clause = ast_car(it);
            if (pscm_form_length(clause, node) < 2)
                pscm_eval_error(node, "case-lambda: invalid clause");
            validate_formals(ast_car(clause), node);
        }
        deliver(m, make_callable((callable_t){
                       .vm = m->vm, .op = CASE_LAMBDA, .env = m->env, .form = m->form, .body = args}));
    } else if (!strcmp(k, "syntax-error")) {
        if (!n || ast_car(args)->type != AST_STRING)
            pscm_eval_error(node, "syntax-error requires a message");
        pscm_eval_error(node, ast_car(args)->value.string.data);
    } else if (!strcmp(k, "lambda")) {
        if (n < 2)
            pscm_eval_error(node, "lambda expects parameters and a body");
        deliver(m, procedure(m, ast_car(args), ast_cdr(args)));
    } else if (!strcmp(k, "set!") || !strcmp(k, "define")) {
        if (n < 2)
            pscm_eval_error(node, "expected a binding and value");
        ast_node_t *target = ast_car(args), *body = ast_cdr(args);
        if (!strcmp(k, "define") && ast_is_pair(target) && ast_is_symbol(ast_car(target))) {
            pscm_define(pscm_definition_scope(m->env, identifier_key(ast_car(target))), identifier_key(ast_car(target)),
                        procedure(m, ast_cdr(target), body));
            deliver(m, SCM_VOID);
        } else {
            if (n != 2 || !ast_is_symbol(target))
                pscm_eval_error(node, "expected a binding name and value");
            frame_t *f = push(m, ASSIGN);
            f->rest = target;
            f->flag = !strcmp(k, "set!");
            eval(m, m->env, ast_car(body));
        }
    } else if (!strcmp(k, "delay") || !strcmp(k, "delay-force")) {
        if (n != 1)
            pscm_eval_error(node, "delay expects one expression");
        scm_val thunk = procedure(m, ast_cdr(args), args);
        deliver(m, scm_new_promise(!strcmp(k, "delay") ? SCM_PROMISE_DELAYED : SCM_PROMISE_LAZY, thunk));
    } else if (!strcmp(k, "define-record-type")) {
        pscm_define_record(m->env, args);
        deliver(m, SCM_VOID);
    } else if (!strcmp(k, "define-syntax")) {
        define_syntax(m, m->env, node, args);
        deliver(m, SCM_VOID);
    } else if (!strcmp(k, "let-syntax") || !strcmp(k, "letrec-syntax")) {
        if (n < 2)
            pscm_eval_error(node, "expected syntax bindings and a body");
        environment_t *local = pscm_make_environment(m->env);
        ast_node_t *specs = ast_car(args);
        pscm_form_length(specs, node);
        for (; ast_is_pair(specs); specs = ast_cdr(specs)) {
            ast_node_t *spec = ast_car(specs);
            if (pscm_form_length(spec, spec) != 2)
                pscm_eval_error(spec, "invalid syntax binding");
            pscm_install_transformer(m->vm, local, !strcmp(k, "let-syntax") ? m->env : local, ast_car(spec),
                                     ast_car(ast_cdr(spec)));
        }
        binding_body(m, m->env, local, ast_cdr(args));
    } else if (!strcmp(k, "include") || !strcmp(k, "include-ci"))
        deliver(m, pscm_evaluate_include(m->vm, m->env, node, !strcmp(k, "include-ci")));
    else if (!strcmp(k, "cond-expand")) {
        const char *error;
        ast_node_t *body = select_features(args, pscm_vm_library_available, m->vm, &error);
        if (error)
            pscm_eval_error(node, error);
        if (body)
            sequence(m, m->env, body);
        else
            deliver(m, SCM_VOID);
    } else if (!strcmp(k, "define-values")) {
        if (n != 2)
            pscm_eval_error(node, "define-values expects formals and a producer expression");
        validate_formals(ast_car(args), node);
        frame_t *f = push(m, ASSIGN);
        f->rest = ast_car(args);
        f->flag = 2;
        eval(m, m->env, ast_car(ast_cdr(args)));
    } else if (!strcmp(k, "guard")) {
        if (n < 2)
            pscm_eval_error(node, "guard expects clauses and a body");
        start_guard(m, args);
    } else if (!strcmp(k, "cond")) {
        clauses(m, args, 0, SCM_VOID);
    } else if (!strcmp(k, "parameterize")) {
        if (n < 2)
            pscm_eval_error(node, "parameterize expects bindings and a body");
        parameters(m, args);
    } else {
        static const char *const names[] = {"let", "let*", "letrec", "letrec*", "let-values", "let*-values"};
        size_t i = 0;
        while (i < sizeof(names) / sizeof(*names) && strcmp(names[i], k))
            i++;
        if (i == sizeof(names) / sizeof(*names))
            pscm_eval_error(node, "invalid use of syntax");
        if (n < 2)
            pscm_eval_error(node, "expected bindings and a body");
        start_bind(m, args, (binding_mode_t)i);
    }
}

static void trace_extent(scm_marker_t *marker, void *data) {
    extent_t *e = data;
    scm_mark_pointer(marker, e->parent);
    scm_mark_value(marker, e->before);
    scm_mark_value(marker, e->after);
    scm_mark_value(marker, e->parameters);
    trace_handlers(marker, &e->handlers);
    for (int i = 0; i < 3; i++)
        scm_mark_value(marker, e->ports[i]);
}

static extent_t *new_extent(machine_t *m) {
    extent_t *e = scm_session_object(sizeof(*e), trace_extent, NULL);
    e->parent = m->vm->extent;
    e->handlers = handlers();
    e->parameters = SCM_NIL;
    e->ports[0] = scm_current_input_port();
    e->ports[1] = scm_current_output_port();
    e->ports[2] = scm_current_error_port();
    return e;
}

static void switch_extent(machine_t *m, extent_t *e) {
    pscm_vm *vm = m->vm;
    vm->extent = e;
    vm->runtime.input_port = e ? e->ports[0] : as_callable(vm->port_parameters[0])->initial;
    vm->runtime.output_port = e ? e->ports[1] : as_callable(vm->port_parameters[1])->initial;
    vm->runtime.error_port = e ? e->ports[2] : as_callable(vm->port_parameters[2])->initial;
    restore_handlers(e == m->base ? &m->initial_handlers : &e->handlers);
}

static void enter_extent(machine_t *m, extent_t *e) {
    switch_extent(m, e);
    push(m, LEAVE_EXTENT)->extent = e;
}

static void trace_frames(scm_marker_t *marker, frame_t *frames, size_t count) {
    for (size_t i = 0; i < count; i++) {
        frame_t *f = &frames[i];
        scm_mark_pointer(marker, f->env);
        scm_mark_pointer(marker, f->local);
        scm_mark_pointer(marker, f->extent);
        scm_mark_pointer(marker, f->target);
        scm_mark_pointer(marker, f->pending);
        scm_mark_pointer(marker, f->submission);
        scm_mark_value(marker, f->accumulated);
        for (size_t j = 0; j < f->count; j++)
            scm_mark_value(marker, f->args[j]);
    }
}

static void trace_snapshot(scm_marker_t *marker, void *data) {
    snapshot_t *s = data;
    scm_mark_pointer(marker, s->extent);
    trace_handlers(marker, &s->handlers);
    trace_frames(marker, s->frames, s->count);
}

static void dispose_snapshot(void *data) {
    snapshot_t *s = data;
    for (size_t i = 0; i < s->count; i++)
        if (s->frames[i].form) pscm_release_form(s->vm, s->frames[i].form);
}

static snapshot_t *capture(machine_t *m) {
    snapshot_t *s =
        scm_session_object(sizeof(*s) + m->count * sizeof(frame_t), trace_snapshot, dispose_snapshot);
    s->vm = m->vm;
    s->extent = m->vm->extent;
    s->handlers = handlers();
    s->barrier = m->vm->machine_barrier;
    s->count = m->count;
    if (s->count) memcpy(s->frames, m->frames, s->count * sizeof(frame_t));
    for (size_t i = 0; i < s->count; i++) {
        frame_t *f = &s->frames[i];
        if (f->form) f->form->owners++;
        capture_env(f->env);
        capture_env(f->local);
        for (pending_t *p = f->pending; p && !p->shared; p = p->next)
            p->shared = 1;
    }
    return s;
}

static void discard_frames(machine_t *m) {
    while (m->count) {
        frame_t *f = &m->frames[m->count - 1];
        if (f->kind == SCOPE) release_scope(f);
        pop(m);
    }
    m->env = NULL;
}

static void save_value(frame_t *f, scm_val value) { f->args[f->count++] = value; }

static void transfer(machine_t *m, snapshot_t *target, scm_val value) {
    // At each step run one wind thunk in the surrounding dynamic environment.
    // The pending transfer is itself capturable if a thunk calls call/cc.
    while (m->vm->extent != target->extent) {
        extent_t *current = m->vm->extent, *inward = NULL, *p = target->extent;
        while (p && p != current) {
            inward = p;
            p = p->parent;
        }
        if (p != current) {
            switch_extent(m, current->parent);
            if (!current->after) continue;
            frame_t *f = push(m, TRANSFER);
            f->target = target;
            save_value(f, value);
            apply(m, current->after, 0, NULL);
        } else {
            if (!inward->before) {
                switch_extent(m, inward);
                continue;
            }
            frame_t *f = push(m, REENTER);
            f->target = target;
            f->extent = inward;
            save_value(f, value);
            apply(m, inward->before, 0, NULL);
        }
        return;
    }
    reserve(m, target->count);
    if (target->count) memcpy(m->frames, target->frames, target->count * sizeof(frame_t));
    m->count = target->count;
    for (size_t i = 0; i < m->count; i++)
        if (m->frames[i].form) m->frames[i].form->owners++;
    restore_handlers(&target->handlers);
    deliver(m, value);
}

static void parameters(machine_t *m, ast_node_t *args) {
    ast_node_t *specs = ast_car(args);
    pscm_form_length(specs, m->node);
    for (ast_node_t *p = specs; ast_is_pair(p); p = ast_cdr(p))
        if (pscm_form_length(ast_car(p), m->node) != 2)
            pscm_eval_error(ast_car(p), "invalid parameter binding");
    if (ast_is_nil(specs)) {
        binding_body(m, m->env, m->env, ast_cdr(args));
        return;
    }
    frame_t *f = push(m, PARAM_NAME);
    f->rest = specs;
    f->body = ast_cdr(args);
    save_value(f, SCM_NIL);
    eval(m, m->env, ast_car(ast_car(specs)));
}

static extent_t *parameter_extent(machine_t *m, scm_val bindings) {
    extent_t *e = new_extent(m);
    e->parameters = bindings;
    for (scm_val items = e->parameters; scm_is_pair(items); items = scm_cdr(items)) {
        scm_val pair = scm_car(items);
        for (int i = 0; i < 3; i++)
            if (scm_car(pair) == m->vm->port_parameters[i]) {
                scm_val port = scm_cdr(pair);
                if (!(i ? scm_is_output_port(port) : scm_is_input_port(port)))
                    scm_runtime_error("invalid current port direction");
                e->ports[i] = port;
            }
    }
    return e;
}

static void finish_parameter(machine_t *m, frame_t *f) {
    scm_val pair = scm_cons(f->args[1], m->value);
    f->args[0] = scm_cons(pair, f->args[0]);
    f->count = 1;
    f->rest = ast_cdr(f->rest);
    if (ast_is_pair(f->rest)) {
        f->kind = PARAM_NAME;
        eval(m, f->env, ast_car(ast_car(f->rest)));
    } else {
        extent_t *e = parameter_extent(m, f->args[0]);
        ast_node_t *body = f->body;
        pop(m);
        enter_extent(m, e);
        binding_body(m, m->env, m->env, body);
    }
}

static void save_compiled_parameter(frame_t *f, scm_val converted) {
    scm_val pair = scm_car(f->args[1]);
    f->accumulated = scm_cons(scm_cons(scm_car(pair), converted), f->accumulated);
    f->args[1] = scm_cdr(f->args[1]);
}

static void convert_compiled_parameters(machine_t *m, frame_t *f) {
    while (scm_is_pair(f->args[1])) {
        scm_val pair = scm_car(f->args[1]);
        callable_t *p = as_callable(scm_car(pair));
        if (!p || p->op != PARAMETER) scm_runtime_error("parameterize: expected parameter");
        scm_val value = scm_cdr(pair);
        if (p->converter) {
            apply(m, p->converter, 1, &value);
            return;
        }
        save_compiled_parameter(f, value);
    }
    extent_t *e = parameter_extent(m, f->accumulated);
    scm_val thunk = f->args[0];
    pop(m);
    enter_extent(m, e);
    apply(m, thunk, 0, NULL);
}

scm_val pscm_compiled_entry(pscm_vm *vm) {
    return make_callable((callable_t){.vm = vm, .op = RUN_COMPILED});
}

scm_val pscm_parameterize_procedure(pscm_vm *vm) {
    return make_callable((callable_t){.vm = vm, .op = BIND_PARAMETERS});
}

static void start_guard(machine_t *m, ast_node_t *args) {
    ast_node_t *spec = ast_car(args);
    if (!pscm_form_length(spec, m->node) || !ast_is_symbol(ast_car(spec)))
        pscm_eval_error(spec, "guard expects a condition variable");
    frame_t *f = push(m, GUARD_CLAUSES);
    f->rest = spec;
    snapshot_t *destination = capture(m);
    pop(m);
    scm_val handler = make_callable((callable_t){.vm = m->vm, .op = GUARD_HANDLER, .snapshot = destination});
    extent_t *e = new_extent(m);
    if (e->handlers.count == SCM_HANDLER_LIMIT) scm_runtime_error("exception handler limit exceeded");
    e->handlers.values[e->handlers.count++] = handler;
    enter_extent(m, e);
    binding_body(m, m->env, m->env, ast_cdr(args));
}

static void map_next(machine_t *m, frame_t *f) {
    size_t n = f->count - 1;
    for (size_t i = 0; i < n; i++) {
        if (scm_is_nil(f->args[i + 1])) {
            scm_val value = f->flag ? SCM_VOID : scm_reverse(f->accumulated);
            pop(m);
            deliver(m, value);
            return;
        }
    }
    for (size_t i = 0; i < n; i++) {
        scm_val list = f->args[i + 1];
        if (!scm_is_pair(list)) scm_runtime_error("map or for-each: expected a proper list");
        m->args[i] = scm_car(list);
        f->args[i + 1] = scm_cdr(list);
    }
    apply(m, f->args[0], n, m->args);
}

static void raise_object(machine_t *m, scm_val obj, int continuable) {
    if (!scm_control()->handler_count) {
        deliver(m, scm_raise(obj));
        return;
    }
    extent_t *e = new_extent(m);
    scm_val handler = e->handlers.values[--e->handlers.count];
    enter_extent(m, e);
    if (!continuable) save_value(push(m, SECONDARY), obj);
    apply(m, handler, 1, &obj);
}

static void force_promise(machine_t *m, scm_promise_t *p) {
    if (p->state == SCM_PROMISE_READY) {
        deliver(m, p->content);
        return;
    }
    frame_t *f = push(m, FORCED);
    save_value(f, scm_from_ptr(p));
    save_value(f, p->content);
    apply(m, p->content, 0, NULL);
}

static void search_next(machine_t *m, frame_t *f) {
    scm_val list = f->args[1];
    if (scm_is_nil(list)) {
        pop(m);
        deliver(m, SCM_FALSE);
        return;
    }
    scm_val item = scm_car(list);
    scm_val args[] = {f->args[0], f->flag ? scm_car(item) : item};
    apply(m, f->args[2], 2, args);
}

static void invoke(machine_t *m) {
    callable_t *p = m->direct ? m->direct : as_callable(m->proc);
    m->direct = NULL;
    tick(m->vm);
    if (!p) {
        scm_closure_t *closure = scm_is_closure(m->proc) ? scm_to_ptr(m->proc) : NULL;
        if (closure && closure->compiled_proc) {
            m->value = closure->compiled_proc(m->proc, scm_identity_cont(), m->argc, m->args);
            m->action = COMPILED_STEP;
        } else deliver(m, scm_call_array(m->proc, m->argc, m->args));
        return;
    }
    if (p->vm != m->vm) scm_runtime_error("procedure belongs to a different VM");
    size_t n = m->argc;
    scm_val *v = m->args;
    drop_tail_scopes(m);
    switch (p->op) {
    case MEMBER:
    case ASSOC: {
        if (n == 2) {
            deliver(m, p->op == MEMBER ? scm_member(v[0], v[1]) : scm_assoc(v[0], v[1]));
            return;
        }
        if (n != 3 || !scm_is_closure(v[2])) scm_runtime_error("member or assoc: expected a comparator");
        frame_t *f = push(m, SEARCHED);
        f->flag = p->op == ASSOC;
        for (size_t i = 0; i < 3; i++)
            save_value(f, v[i]);
        search_next(m, f);
        return;
    }
    case FORCE:
        if (n != 1) scm_runtime_error("force expects one argument");
        if (scm_is_promise(v[0]))
            force_promise(m, scm_promise_root(v[0]));
        else
            deliver(m, v[0]);
        return;
    case EVAL_DATUM: {
        if (n != 2)
            scm_runtime_error("eval: expected datum and environment");
        environment_t *env = pscm_environment_scope(m->vm, v[1]);
        if (scm_is_pair(v[0]) && scm_is_symbol(scm_car(v[0]))) {
            scm_symbol_t *head = scm_to_ptr(scm_car(v[0]));
            binding_t *b = memchr(head->name, 0, head->length) ? NULL : pscm_find_binding(env, head->name);
            if (b && b->origin)
                b = b->origin;
            scm_val args = scm_cdr(v[0]);
            if (b && b->syntax && !strcmp(b->syntax, "quote") && scm_is_pair(args) &&
                scm_is_nil(scm_cdr(args))) {
                deliver(m, scm_car(args));
                return;
            }
        }
        form_t *form = pscm_datum_form(m->vm, v[0], m->form ? m->form->filename : "<eval>", 1);
        use_form(m, form);
        pscm_release_form(m->vm, form);
        eval(m, env, form->node);
        return;
    }
    case LOAD_FILE: {
        if (!n || n > 2)
            scm_runtime_error("load: expected path and optional environment");
        m->env = n == 2 ? pscm_environment_scope(m->vm, v[1]) : m->vm->global;
        loaded_source_t *owner = scm_session_object(sizeof(*owner), NULL, dispose_loaded);
        owner->vm = m->vm;
        owner->forms = pscm_load_forms(m->vm, v[0]);
        submit(m, owner->forms);
        scm_session_free(owner);
        return;
    }
    case CALL_PORT:
        if (n != 2 || !scm_is_port(v[0]) || !scm_is_closure(v[1]))
            scm_runtime_error("call-with-port: expected port and procedure");
        save_value(push(m, CLOSE_AFTER_CALL), v[0]);
        apply(m, v[1], 1, v);
        return;
    case CASE_LAMBDA: {
        for (ast_node_t *it = p->body; ast_is_pair(it); it = ast_cdr(it)) {
            ast_node_t *clause = ast_car(it), *params = ast_car(clause), *tail = params;
            size_t required = 0;
            while (ast_is_pair(tail)) {
                required++;
                tail = ast_cdr(tail);
            }
            if (n != required && !(ast_is_symbol(tail) && n >= required))
                continue;
            environment_t *env = pscm_make_environment(p->env);
            bind_args(env, params, n, v);
            use_form(m, p->form);
            binding_body(m, p->env, env, ast_cdr(clause));
            return;
        }
        scm_runtime_error("case-lambda: no clause for argument count");
    }
    case INTERPRETED: {
        environment_t *env = pscm_make_environment(p->env);
        bind_args(env, p->parameters, n, v);
        use_form(m, p->form);
        binding_body(m, p->env, env, p->body);
        return;
    }
    case APPLY: {
        if (n < 2) scm_runtime_error("apply: expected a procedure and final argument list");
        scm_val proc = v[0];
        size_t used = scm_spread_arguments(n - 1, v + 1, v);
        apply(m, proc, used, v);
        return;
    }
    case MAP:
    case VECTOR_MAP:
    case VECTOR_EACH:
    case STRING_MAP:
    case STRING_EACH:
    case FOR_EACH: {
        if (n < 2 || !scm_is_closure(v[0]))
            scm_runtime_error("map or for-each: expected procedure and lists");
        if (p->op == VECTOR_MAP || p->op == VECTOR_EACH) {
            for (size_t i = 1; i < n; i++)
                v[i] = scm_vector_to_list(v[i]);
            if (p->op == VECTOR_MAP) push(m, VECTOR_RESULT);
        } else if (p->op == STRING_MAP || p->op == STRING_EACH) {
            for (size_t i = 1; i < n; i++)
                v[i] = scm_string_to_list(v[i]);
            if (p->op == STRING_MAP) push(m, STRING_RESULT);
        }
        frame_t *f = push(m, MAPPED);
        f->flag = p->op == FOR_EACH || p->op == VECTOR_EACH || p->op == STRING_EACH;
        f->accumulated = SCM_NIL;
        for (size_t i = 0; i < n; i++)
            save_value(f, v[i]);
        map_next(m, f);
        return;
    }
    case GUARD_HANDLER: {
        if (n != 1) scm_runtime_error("guard handler expects one object");
        if (p->snapshot->barrier != m->vm->machine_barrier)
            scm_runtime_error("guard crosses a native callback boundary");
        push(m, RERAISE);
        scm_val retry = make_callable((callable_t){.vm = m->vm, .op = RESUME, .snapshot = capture(m)});
        scm_val packet = scm_cons(v[0], retry);
        discard_frames(m);
        transfer(m, p->snapshot, packet);
        return;
    }
    case RUN_COMPILED:
        use_form(m, m->vm->current_form);
        m->compiled_program = 1;
        if (n != 1) scm_runtime_error("compiled entry expects one thunk");
        apply(m, v[0], 0, NULL);
        return;
    case CALL_VALUES:
        if (n != 2) scm_runtime_error("call-with-values: expected producer and consumer");
        save_value(push(m, PRODUCED), v[1]);
        apply(m, v[0], 0, NULL);
        return;
    case CALL_CC: {
        if (n != 1) scm_runtime_error("call/cc: expected one procedure");
        scm_val k = make_callable((callable_t){.vm = m->vm, .op = RESUME, .snapshot = capture(m)});
        apply(m, v[0], 1, &k);
        return;
    }
    case RESUME: {
        if (p->snapshot->barrier != m->vm->machine_barrier)
            scm_runtime_error("continuation crosses a native callback boundary");
        scm_val value = scm_make_values_array(n, v);
        discard_frames(m);
        transfer(m, p->snapshot, value);
        return;
    }
    case WIND: {
        if (n != 3 || !scm_is_closure(v[0]) || !scm_is_closure(v[1]) || !scm_is_closure(v[2]))
            scm_runtime_error("dynamic-wind: expected three procedures");
        extent_t *e = new_extent(m);
        e->before = v[0];
        e->after = v[2];
        frame_t *f = push(m, ENTER_WIND);
        f->extent = e;
        save_value(f, v[1]);
        apply(m, v[0], 0, NULL);
        return;
    }
    case HANDLE: {
        if (n != 2 || !scm_is_closure(v[0]) || !scm_is_closure(v[1]))
            scm_runtime_error("with-exception-handler: expected handler and thunk");
        extent_t *e = new_extent(m);
        if (e->handlers.count == SCM_HANDLER_LIMIT) scm_runtime_error("exception handler limit exceeded");
        e->handlers.values[e->handlers.count++] = v[0];
        enter_extent(m, e);
        apply(m, v[1], 0, NULL);
        return;
    }
    case ERROR_PROC: {
        if (!n || !scm_is_string(v[0])) scm_runtime_error("error: expected a message string");
        scm_val irritants = SCM_NIL;
        for (size_t i = n; i > 1; i--)
            irritants = scm_cons(v[i - 1], irritants);
        raise_object(m, scm_make_error_object(v[0], irritants), 0);
        return;
    }
    case RAISE:
    case RAISE_CONTINUABLE:
        if (n != 1) scm_runtime_error("raise: expected one object");
        raise_object(m, v[0], p->op == RAISE_CONTINUABLE);
        return;
    case BIND_PARAMETERS: {
        if (n != 2) scm_runtime_error("parameterize: expected thunk and bindings");
        frame_t *f = push(m, COMPILED_PARAM_CONVERTED);
        save_value(f, v[0]);
        save_value(f, v[1]);
        f->accumulated = SCM_NIL;
        convert_compiled_parameters(m, f);
        return;
    }
    case MAKE_PARAMETER:
        if (n < 1 || n > 2 || (n == 2 && !scm_is_closure(v[1])))
            scm_runtime_error("make-parameter: expected value and optional converter");
        if (n == 2) {
            save_value(push(m, CONVERTED), v[1]);
            apply(m, v[1], 1, v);
        } else
            deliver(m, make_callable((callable_t){.vm = m->vm, .op = PARAMETER, .initial = v[0]}));
        return;
    case PARAMETER:
        if (n) scm_runtime_error("parameter: expected zero arguments");
        for (extent_t *e = m->vm->extent; e; e = e->parent) {
            for (scm_val items = e->parameters; scm_is_pair(items); items = scm_cdr(items)) {
                scm_val pair = scm_car(items);
                if (as_callable(scm_car(pair)) == p) {
                    deliver(m, scm_cdr(pair));
                    return;
                }
            }
        }
        deliver(m, p->initial);
        return;
    }
}

static void top_level(machine_t *m, form_t *form) {
    use_form(m, form);
    ast_node_t *node = form->node;
    if (!m->env->immutable && ast_is_pair(node) && pscm_named(ast_car(node), "define-library")) {
        pscm_define_library(m->vm, form);
        deliver(m, SCM_VOID);
    } else if (ast_is_pair(node) && pscm_named(ast_car(node), "import")) {
        pscm_import_libraries(m->vm, m->env, node);
        deliver(m, SCM_VOID);
    } else
        eval(m, m->env, node);
}

static void resume(machine_t *m) {
    frame_t *f = &m->frames[m->count - 1];
    use_form(m, f->form);
    m->env = f->env;
    switch (f->kind) {
    case COMPILED_RETURN:
        m->value = scm_bounce(f->args[0], m->value);
        pop(m);
        m->action = COMPILED_STEP;
        return;
    case CLOSE_AFTER_CALL:
        scm_close_port(f->args[0]);
        pop(m);
        return;
    case SEARCHED:
        if (scm_is_truthy(m->value)) {
            scm_val value = f->flag ? scm_car(f->args[1]) : f->args[1];
            pop(m);
            deliver(m, value);
        } else {
            f->args[1] = scm_cdr(f->args[1]);
            search_next(m, f);
        }
        return;
    case FORCED: {
        scm_promise_t *p = scm_promise_root(f->args[0]);
        scm_val thunk = f->args[1];
        pop(m);
        scm_publish_promise(p, thunk, m->value);
        force_promise(m, p);
        return;
    }
    case TOPLEVEL: {
        form_t *next = f->submission->items[f->next_form++];
        if (f->next_form == f->submission->count) pop(m);
        top_level(m, next);
        return;
    }
    case COND_TEST: {
        ast_node_t *body = f->body, *rest = f->rest;
        scm_val retry = f->args[0], object = f->args[1];
        pop(m);
        if (!scm_is_truthy(m->value))
            clauses(m, rest, retry, object);
        else if (ast_is_pair(body) && auxiliary(m->env, ast_car(body), "=>")) {
            if (pscm_form_length(body, body) != 2) pscm_eval_error(body, "cond => expects one recipient");
            save_value(push(m, ARROW), m->value);
            eval(m, m->env, ast_car(ast_cdr(body)));
        } else if (ast_is_pair(body))
            sequence(m, m->env, body);
        return;
    }
    case STRING_RESULT:
        pop(m);
        deliver(m, scm_list_to_string(m->value));
        return;
    case VECTOR_RESULT:
        pop(m);
        deliver(m, scm_list_to_vector(m->value));
        return;
    case MAPPED:
        if (!f->flag) f->accumulated = scm_cons(m->value, f->accumulated);
        map_next(m, f);
        return;
    case BIND:
        resume_bind(m, f);
        return;
    case ARGUMENTS:
        save_value(f, m->value);
        if (ast_is_pair(f->rest)) {
            ast_node_t *arg = ast_car(f->rest);
            f->rest = ast_cdr(f->rest);
            eval(m, f->env, arg);
        } else {
            apply(m, f->args[0], f->count - 1, f->args + 1);
            pop(m);
        }
        return;
    case PARAM_NAME: {
        callable_t *p = as_callable(m->value);
        if (!p || p->op != PARAMETER) scm_runtime_error("parameterize: expected parameter");
        save_value(f, m->value);
        f->kind = PARAM_VALUE;
        eval(m, f->env, ast_car(ast_cdr(ast_car(f->rest))));
        return;
    }
    case PARAM_VALUE: {
        callable_t *p = as_callable(f->args[1]);
        if (p->converter) {
            f->kind = PARAM_CONVERTED;
            apply(m, p->converter, 1, &m->value);
            return;
        }
        finish_parameter(m, f);
        return;
    }
    case COMPILED_PARAM_CONVERTED:
        save_compiled_parameter(f, m->value);
        convert_compiled_parameters(m, f);
        return;
    case PARAM_CONVERTED:
        finish_parameter(m, f);
        return;
    default:
        break;
    }
    // A following push may grow or reuse the stack. Copy the operands first.
    frame_kind_t kind = f->kind;
    ast_node_t *rest = f->rest;
    int flag = f->flag;
    extent_t *e = f->extent;
    snapshot_t *target = f->target;
    scm_val saved = f->args[0];
    if (kind == SCOPE) release_scope(f);
    pop(m);
    switch (kind) {
    case SCOPE:
        return;
    case SEQUENCE:
        sequence(m, m->env, rest);
        return;
    case BODY_FORM:
        eval(m, m->env, rest);
        return;
    case SHORT_CIRCUIT:
        if (scm_is_truthy(m->value) == flag) logic(m, rest, flag);
        return;
    case BRANCH:
        if (scm_is_truthy(m->value))
            eval(m, m->env, ast_car(rest));
        else if (ast_is_pair(ast_cdr(rest)))
            eval(m, m->env, ast_car(ast_cdr(rest)));
        else
            deliver(m, SCM_VOID);
        return;
    case CASE_KEY:
        case_clauses(m, rest);
        return;
    case GUARD_CLAUSES: {
        environment_t *env = pscm_make_environment(m->env);
        scm_val object = scm_car(m->value), retry = scm_cdr(m->value);
        pscm_define(env, identifier_key(ast_car(rest)), object);
        scope(m, env, m->env);
        m->env = env;
        clauses(m, ast_cdr(rest), retry, object);
        return;
    }
    case RERAISE:
        raise_object(m, m->value, 1);
        return;
    case ARROW:
        apply(m, m->value, 1, &saved);
        return;
    case ASSIGN:
        if (flag == 2) {
            environment_t *prepared = pscm_make_environment(NULL);
            bind_result(prepared, rest, m->value, LET_VALUES);
            pscm_publish_definitions(m->env, prepared);
        } else if (flag) {
            binding_t *b = pscm_find_binding(m->env, identifier_key(rest));
            if (!b) pscm_eval_error(rest, "set! on an unbound variable");
            if (b->origin && b->writable_alias) b = b->origin;
            if (b->origin || b->syntax || b->transformer)
                pscm_eval_error(rest, "cannot assign to imported binding");
            if (b->uninitialized) pscm_eval_error(rest, "assignment to uninitialized recursive binding");
            if (b->builtin) pscm_define(m->vm->global,b->name,m->value);
            else if (b->compiled_slot) *b->compiled_slot = m->value;
            else b->value = m->value;
        } else
            pscm_define(pscm_definition_scope(m->env, identifier_key(rest)), identifier_key(rest), m->value);
        deliver(m, SCM_VOID);
        return;
    case ENTER_WIND:
        enter_extent(m, e);
        apply(m, saved, 0, NULL);
        return;
    case LEAVE_EXTENT:
        switch_extent(m, e->parent);
        if (e->after) {
            save_value(push(m, RETURN_VALUE), m->value);
            apply(m, e->after, 0, NULL);
        }
        return;
    case RETURN_VALUE:
        deliver(m, saved);
        return;
    case PRODUCED: {
        size_t n = scm_values_count(m->value);
        for (size_t i = 0; i < n; i++)
            scm_values_ref(m->value, i, &m->args[i]);
        apply(m, saved, n, m->args);
        return;
    }
    case CONVERTED:
        deliver(m, make_callable(
                       (callable_t){.vm = m->vm, .op = PARAMETER, .converter = saved, .initial = m->value}));
        return;
    case REENTER:
        switch_extent(m, e); /* fall through */
    case TRANSFER:
        transfer(m, target, saved);
        return;
    case SECONDARY: {
        static const char msg[] = "non-continuable exception handler returned";
        raise_object(
            m, scm_make_error_object(scm_make_string(msg, sizeof(msg) - 1), scm_cons(saved, SCM_NIL)), 0);
        return;
    }
    default:
        scm_runtime_error("invalid evaluator frame");
    }
}

static void submit(machine_t *m, form_t *first) {
    if (!first) {
        deliver(m, SCM_VOID);
        return;
    }
    if (!first->next) {
        top_level(m, first);
        return;
    }
    size_t count = 0;
    for (form_t *f = first; f; f = f->next)
        count++;
    submission_t *sources =
        scm_session_object(sizeof(*sources) + count * sizeof(form_t *), NULL, dispose_submission);
    sources->vm = m->vm;
    for (form_t *f = first; f; f = f->next) {
        f->owners++;
        sources->items[sources->count++] = f;
    }
    frame_t *remaining = push(m, TOPLEVEL);
    remaining->submission = sources;
    remaining->next_form = 1;
    top_level(m, first);
}

static void trace_machine(scm_marker_t *marker, void *data) {
    machine_t *m = data;
    pscm_trace_roots(marker, m->vm);
    scm_mark_pointer(marker, m->frames);
    trace_frames(marker, m->frames, m->count);
    scm_mark_pointer(marker, m->env);
    scm_mark_pointer(marker, m->base);
    trace_handlers(marker, &m->initial_handlers);
    if (m->action == RETURN || m->action == COMPILED_STEP) scm_mark_value(marker, m->value);
    if (m->action == INVOKE) {
        scm_mark_pointer(marker, m->direct);
        scm_mark_value(marker, m->proc);
        for (size_t i = 0; i < m->argc; i++) scm_mark_value(marker, m->args[i]);
    }
}

static scm_val dispatch(void *data, size_t argc, const scm_val *argv) {
    (void)argc;
    (void)argv;
    machine_t *m = data;
    if (m->recovering) {
        scm_val condition = m->condition;
        if (m->diagnostic)
            condition = scm_make_error_object(scm_make_string(m->diagnostic, strlen(m->diagnostic)), SCM_NIL);
        raise_object(m, condition, 0);
        m->recovering = 0;
    } else if (m->source) {
        submit(m, m->source);
    } else if (m->body) {
        use_form(m, m->vm->current_form);
        sequence(m, m->env, m->body);
    }
    for (;;) {
        pscm_vm *vm = m->vm;
        if ((vm->gc_entry || m->compiled_program) && vm->entries == 2 && vm->machines == 1 && vm->runtime.bytes >= vm->gc_next) {
            scm_runtime_collect(&vm->runtime, trace_machine, m);
            pscm_schedule_gc(vm);
        }
        if (m->action == EVAL)
            evaluate(m);
        else if (m->action == INVOKE)
            invoke(m);
        else if (m->action == COMPILED_STEP) {
            if (!scm_is_thunk(m->value)) deliver(m, m->value);
            else {
                scm_thunk_t *t = scm_to_ptr(m->value);
                if (as_callable(t->closure)) {
                    if (!t->argc) scm_runtime_error("missing compiled continuation");
                    if (t->args[0] != scm_identity_cont())
                        save_value(push(m, COMPILED_RETURN), t->args[0]);
                    apply(m, t->closure, t->argc - 1, t->args + 1);
                } else m->value = scm_invoke(t->closure, t->argc, t->args);
            }
        } else if (m->count)
            resume(m);
        else
            return m->value;
    }
}

static scm_val run(machine_t *m) {
    pscm_vm *vm = m->vm;
    m->base = vm->extent;
    m->initial_handlers = handlers();
    uint64_t previous = vm->machine_barrier;
    if (vm->machines >= DEPTH_LIMIT) scm_runtime_error("nested native invocation limit exceeded");
    vm->machine_barrier = vm->machines++ ? ++vm->next_barrier : 0;
    pscm_error error;
    scm_val value;
    int ok = pscm_with_vm(vm, dispatch, m, 0, NULL, &value, &error);
    while (!ok && !m->recovering && error.status == PSCM_ERROR && vm->extent != m->base &&
           vm->extent->handlers.count > m->initial_handlers.count && !vm->interrupted) {
        restore_handlers(&vm->extent->handlers);
        vm->current_form = m->form;
        m->condition = error.condition;
        m->diagnostic = error.has_condition ? NULL : error.message;
        m->recovering = 1;
        ok = pscm_with_vm(vm, dispatch, m, 0, NULL, &value, &error);
    }
    discard_frames(m);
    if (m->frames) scm_session_free(m->frames);
    if (m->form) pscm_release_form(vm, m->form);
    // pscm_with_vm restored the enclosing source and runtime error boundary.
    // Normal exits and Scheme errors leave dynamic extents inside-out.
    while (vm->extent != m->base) {
        extent_t *leaving = vm->extent;
        switch_extent(m, leaving->parent);
        if (!leaving->after || error.status == PSCM_EMERGENCY_EXIT) continue;
        vm->exit_status = PSCM_OK;
        pscm_error cleanup;
        if (!pscm_call(vm, leaving->after, 0, NULL, NULL, &cleanup)) {
            error = cleanup;
            ok = 0;
        }
    }
    restore_handlers(&m->initial_handlers);
    vm->machines--;
    vm->machine_barrier = previous;
    if (ok) return value;
    if (error.status == PSCM_EXIT || error.status == PSCM_EMERGENCY_EXIT) {
        vm->exit_status = error.status;
        vm->exit_value = error.exit_value;
    }
    if (error.has_condition) return scm_unhandled_condition(error.condition, error.message);
    scm_runtime_error("%s", error.message);
}

scm_val pscm_evaluate_forms(pscm_vm *vm, environment_t *env, form_t *forms) {
    machine_t m = {.vm = vm, .action = RETURN, .value = SCM_VOID, .env = env, .source = forms};
    return run(&m);
}

scm_val pscm_sequence(pscm_vm *vm, environment_t *env, ast_node_t *body) {
    machine_t m = {.vm = vm, .action = RETURN, .value = SCM_VOID, .env = env, .body = body};
    return run(&m);
}

static scm_val call_vm_proc(void *data, size_t argc, const scm_val *argv) {
    callable_t *p = data;
    machine_t m = {.vm = p->vm, .direct = p};
    apply(&m, SCM_VOID, argc, argv);
    return run(&m);
}

void pscm_install_control(pscm_vm *vm) {
    static const struct {
        const char *name;
        operation_t op;
    } names[] = {{"eval", EVAL_DATUM}, {"load", LOAD_FILE}, {"call-with-port", CALL_PORT}, {"member", MEMBER},
                 {"assoc", ASSOC},
                 {"force", FORCE},
                 {"map", MAP},
                 {"for-each", FOR_EACH},
                 {"string-map", STRING_MAP},
                 {"string-for-each", STRING_EACH},
                 {"vector-map", VECTOR_MAP},
                 {"vector-for-each", VECTOR_EACH},
                 {"apply", APPLY},
                 {"call/cc", CALL_CC},
                 {"call-with-current-continuation", CALL_CC},
                 {"call-with-values", CALL_VALUES},
                 {"dynamic-wind", WIND},
                 {"with-exception-handler", HANDLE},
                 {"raise", RAISE},
                 {"raise-continuable", RAISE_CONTINUABLE},
                 {"error", ERROR_PROC},
                 {"make-parameter", MAKE_PARAMETER}};
    for (size_t i = 0; i < sizeof(names) / sizeof(*names); i++)
        pscm_define(vm->global, names[i].name, make_callable((callable_t){.vm = vm, .op = names[i].op}));
    const char *names_port[] = {"current-input-port", "current-output-port", "current-error-port"};
    scm_val ports[] = {scm_current_input_port(), scm_current_output_port(), scm_current_error_port()};
    for (int i = 0; i < 3; i++) {
        vm->port_parameters[i] = make_callable((callable_t){.vm = vm, .op = PARAMETER, .initial = ports[i]});
        pscm_define(vm->global, names_port[i], vm->port_parameters[i]);
    }
}
