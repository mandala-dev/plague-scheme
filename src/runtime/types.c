#include "types.h"
#include "session.h"
#include "utf8.h"
#include "unicode.h"
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// Boehm GC integration
// Define PSCM_USE_BOEHM_GC to enable garbage collection
#ifdef PSCM_USE_BOEHM_GC
#include <gc.h>
#define default_alloc(size) GC_MALLOC(size)
#define default_free(ptr) GC_FREE(ptr)
#else
// Fallback allocator (no GC - memory is never freed)
static void *default_alloc(size_t size) {
    void *ptr = malloc(size);
    if (!ptr) {
        scm_runtime_error("Out of memory\n");
    }
    memset(ptr, 0, size);
    return ptr;
}
#define default_free(ptr) free(ptr)
#endif

struct scm_allocation {
    scm_allocation_t *next;
    scm_allocation_t **previous;
    size_t size;
    scm_allocation_t *pending;
    scm_trace_fn trace;
    scm_dispose_fn dispose;
    int marked;
    union { long double number; void *pointer; uint64_t word; } alignment;
};

static scm_runtime_session_t *active_session;
static scm_error_boundary_t *active_error;
static scm_control_t default_control;

const scm_host_services_t *scm_services(void) {
    static const scm_host_services_t defaults = {0};
    return active_session ? &active_session->services : &defaults;
}

scm_control_t *scm_control(void) {
    return active_session ? &active_session->control : &default_control;
}

void scm_runtime_enter(scm_runtime_session_t *session, scm_error_boundary_t *error) {
    error->previous = active_error;
    error->previous_session = active_session;
    active_session = session;
    active_error = error;
}

void scm_runtime_leave(void) {
    active_session = active_error->previous_session;
    active_error = active_error->previous;
}

scm_val scm_unhandled_condition(scm_val object, const char *message) {
    if (active_error) {
        *active_error->has_condition = 1;
        *active_error->condition = object;
        snprintf(active_error->message, active_error->message_size, "%s", message);
        longjmp(active_error->jump, 1);
    }
    scm_runtime_error("%s\n", message);
}

void scm_runtime_error(const char *format, ...) {
    va_list args;
    va_start(args, format);
    if (active_error) {
        *active_error->has_condition = 0;
        *active_error->condition = SCM_VOID;
        vsnprintf(active_error->message, active_error->message_size, format, args);
        va_end(args);
        longjmp(active_error->jump, 1);
    }
    vfprintf(stderr, format, args);
    va_end(args);
    exit(1);
}

scm_val scm_initialized(scm_val value) {
    if (value == SCM_UNINITIALIZED) scm_runtime_error("uninitialized recursive binding");
    return value;
}

void *scm_session_object(size_t size, scm_trace_fn trace, scm_dispose_fn dispose) {
    if (!active_session) return default_alloc(size);
    const size_t limit = 64u * 1024u * 1024u;
    if (size > limit - sizeof(scm_allocation_t) ||
        active_session->bytes > limit - sizeof(scm_allocation_t) - size) {
        scm_runtime_error("Scheme session memory limit exceeded\n");
    }
    size_t total = sizeof(scm_allocation_t) + size;
    scm_allocation_t *allocation = calloc(1, total);
    if (!allocation) scm_runtime_error("Out of memory\n");
    allocation->size = total;
    allocation->trace = trace;
    allocation->dispose = dispose;
    allocation->next = active_session->allocations;
    allocation->previous = &active_session->allocations;
    if (allocation->next) allocation->next->previous = &allocation->next;
    active_session->allocations = allocation;
    active_session->bytes += total;
    return allocation + 1;
}

void *scm_session_alloc(size_t size) {
    return scm_session_object(size, NULL, NULL);
}

static void discard(scm_runtime_session_t *session, scm_allocation_t *allocation) {
    *allocation->previous = allocation->next;
    if (allocation->next) allocation->next->previous = allocation->previous;
    session->bytes -= allocation->size;
    if (allocation->dispose) allocation->dispose(allocation + 1);
    free(allocation);
}

void scm_session_free(void *ptr) {
    if (!active_session) {
        default_free(ptr);
        return;
    }
    discard(active_session, (scm_allocation_t *)ptr - 1);
}

void scm_runtime_clear(scm_runtime_session_t *session) {
    while (session->allocations) discard(session, session->allocations);
    memset(session, 0, sizeof(*session));
}

#define scm_alloc scm_session_alloc
#define scm_free scm_session_free

// Symbol table for interning
#define SYMBOL_TABLE_SIZE 1024
static scm_val symbol_table[SYMBOL_TABLE_SIZE];

void scm_mark_pointer(scm_marker_t *marker, void *ptr) {
    if (!ptr) return;
    scm_allocation_t *allocation = (scm_allocation_t *)ptr - 1;
    if (allocation->marked) return;
    allocation->marked = 1;
    allocation->pending = marker->pending;
    marker->pending = allocation;
}

void scm_mark_value(scm_marker_t *marker, scm_val value) {
    if (scm_is_ptr(value)) scm_mark_pointer(marker, scm_to_ptr(value));
}

void scm_mark_control(scm_marker_t *marker, const scm_control_t *control) {
    scm_mark_value(marker, control->identity);
    if (control->escaping) {
        scm_mark_value(marker, control->escape_value);
        scm_mark_value(marker, control->escape_target);
    }
    for (int i = 0; i < control->handler_count; i++) scm_mark_value(marker, control->handlers[i]);
}

void scm_runtime_collect(scm_runtime_session_t *session, scm_trace_fn roots, void *context) {
    scm_marker_t marker = {0};
    roots(&marker, context);
    scm_mark_value(&marker, session->input_port);
    scm_mark_value(&marker, session->output_port);
    scm_mark_value(&marker, session->error_port);
    scm_mark_control(&marker, &session->control);
    while (marker.pending) {
        scm_allocation_t *object = marker.pending;
        marker.pending = object->pending;
        if (object->trace) object->trace(&marker, object + 1);
    }
    // Reinsert surviving weak symbols to preserve their linear probe chains.
    scm_val symbols[SYMBOL_TABLE_SIZE] = {0};
    for (size_t i = 0; i < SYMBOL_TABLE_SIZE; i++) {
        scm_val value = session->symbols[i];
        if (!value) continue;
        scm_symbol_t *symbol = scm_to_ptr(value);
        if (!((scm_allocation_t *)symbol - 1)->marked) continue;
        size_t slot = symbol->hash % SYMBOL_TABLE_SIZE;
        while (symbols[slot]) slot = (slot + 1) % SYMBOL_TABLE_SIZE;
        symbols[slot] = value;
    }
    memcpy(session->symbols, symbols, sizeof(symbols));
    for (scm_allocation_t *object = session->allocations; object;) {
        scm_allocation_t *next = object->next;
        if (object->marked) object->marked = 0;
        else discard(session, object);
        object = next;
    }
}

static uint32_t hash_string(const char *s, size_t len) {
    uint32_t hash = 5381;
    for (size_t i = 0; i < len; i++) {
        hash = ((hash << 5) + hash) + (uint32_t)s[i];
    }
    return hash;
}

typedef struct {
    scm_header_t header;
    scm_val type_test;
    scm_val equal;
    scm_val ordering;
    scm_val hash;
} scm_comparator_t;

typedef struct hash_entry {
    scm_val key;
    scm_val value;
    size_t hash;
    struct hash_entry *next;
} hash_entry_t;

typedef struct {
    scm_header_t header;
    scm_comparator_t *comparator;
    size_t count;
    size_t capacity;
    hash_entry_t **buckets;
} scm_hash_table_t;

static void trace_values(scm_marker_t *marker, const scm_val *values, size_t count) {
    for (size_t i = 0; i < count; i++) scm_mark_value(marker, values[i]);
}

static void trace_object(scm_marker_t *marker, void *object) {
    switch (((scm_header_t *)object)->type) {
        case SCM_TYPE_PORT:
            scm_mark_pointer(marker, ((scm_port_t *)object)->storage);
            break;
        case SCM_TYPE_PAIR: {
            scm_pair_t *p = object;
            scm_mark_value(marker, p->car);
            scm_mark_value(marker, p->cdr);
            break;
        }
        case SCM_TYPE_VECTOR: {
            scm_vector_t *v = object;
            trace_values(marker, v->elements, v->length);
            break;
        }
        case SCM_TYPE_CLOSURE: {
            scm_closure_t *c = object;
            trace_values(marker, c->free_vars, c->num_free);
            if (c->header.flags & SCM_CLOSURE_MANAGED_DATA) scm_mark_pointer(marker, c->array_data);
            break;
        }
        case SCM_TYPE_THUNK: {
            scm_thunk_t *t = object;
            scm_mark_value(marker, t->closure);
            trace_values(marker, t->args, t->argc);
            break;
        }
        case SCM_TYPE_VALUES: {
            scm_values_t *v = object;
            trace_values(marker, v->values, v->count);
            break;
        }
        case SCM_TYPE_COMPLEX: {
            scm_complex_t *z = object;
            scm_mark_value(marker, z->real);
            scm_mark_value(marker, z->imag);
            break;
        }
        case SCM_TYPE_COMPARATOR: {
            scm_comparator_t *c = object;
            scm_mark_value(marker, c->type_test);
            scm_mark_value(marker, c->equal);
            scm_mark_value(marker, c->ordering);
            scm_mark_value(marker, c->hash);
            break;
        }
        case SCM_TYPE_HASH_TABLE: {
            scm_hash_table_t *t = object;
            scm_mark_pointer(marker, t->comparator);
            scm_mark_pointer(marker, t->buckets);
            for (size_t i = 0; i < t->capacity; i++) {
                for (hash_entry_t *e = t->buckets[i]; e; e = e->next) {
                    scm_mark_pointer(marker, e);
                    scm_mark_value(marker, e->key);
                    scm_mark_value(marker, e->value);
                }
            }
            break;
        }
    }
}

static void hash_table_error(const char *procedure, const char *message) {
    scm_runtime_error("%s: %s\n", procedure, message);
}

scm_val scm_make_comparator(scm_val type_test, scm_val equal, scm_val ordering, scm_val hash) {
    if ((!scm_is_closure(type_test) && type_test != SCM_TRUE) ||
        !scm_is_closure(equal) ||
        (!scm_is_closure(ordering) && ordering != SCM_FALSE) ||
        (!scm_is_closure(hash) && hash != SCM_FALSE)) {
        hash_table_error("make-comparator", "invalid comparator procedures");
    }

    scm_comparator_t *comparator = scm_session_object(sizeof(*comparator), trace_object, NULL);
    comparator->header = (scm_header_t){.type = SCM_TYPE_COMPARATOR, .size = sizeof(*comparator)};
    comparator->type_test = type_test;
    comparator->equal = equal;
    comparator->ordering = ordering;
    comparator->hash = hash;
    return scm_from_ptr(comparator);
}

scm_val scm_string_hash(scm_val value) {
    if (!scm_is_string(value)) hash_table_error("string-hash", "expected a string");
    scm_string_t *string = scm_to_ptr(value);
    return scm_from_fixnum(hash_string(string->data, string->length));
}

scm_val scm_hash_tablep(scm_val value) {
    return scm_is_ptr(value) && scm_ptr_type(value) == SCM_TYPE_HASH_TABLE
        ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_make_hash_table(scm_val value) {
    if (!scm_is_ptr(value) || scm_ptr_type(value) != SCM_TYPE_COMPARATOR) {
        hash_table_error("make-hash-table", "expected a comparator");
    }
    scm_comparator_t *comparator = scm_to_ptr(value);
    if (comparator->hash == SCM_FALSE) {
        hash_table_error("make-hash-table", "expected a hashable comparator");
    }

    scm_hash_table_t *table = scm_session_object(sizeof(*table), trace_object, NULL);
    table->header = (scm_header_t){.type = SCM_TYPE_HASH_TABLE, .size = sizeof(*table)};
    table->comparator = comparator;
    table->count = 0;
    table->capacity = 8;
    table->buckets = scm_alloc(table->capacity * sizeof(*table->buckets));
    return scm_from_ptr(table);
}

static scm_hash_table_t *get_hash_table(scm_val value, const char *procedure) {
    if (scm_hash_tablep(value) == SCM_FALSE) {
        hash_table_error(procedure, "expected a hash table");
    }
    return scm_to_ptr(value);
}

static size_t hash_table_key_hash(scm_hash_table_t *table, scm_val key, const char *procedure) {
    scm_comparator_t *comparator = table->comparator;
    if (comparator->type_test != SCM_TRUE &&
        scm_is_false(scm_call(comparator->type_test, 1, key))) {
        hash_table_error(procedure, "key rejected by comparator");
    }
    scm_val hash = scm_call(comparator->hash, 1, key);
    if (!scm_is_fixnum(hash) || scm_to_fixnum(hash) < 0) {
        hash_table_error(procedure, "comparator hash must be a nonnegative exact integer");
    }
    return (size_t)scm_to_fixnum(hash);
}

static hash_entry_t **hash_table_find(scm_hash_table_t *table, scm_val key, size_t hash) {
    hash_entry_t **slot = &table->buckets[hash % table->capacity];
    while (*slot) {
        hash_entry_t *entry = *slot;
        if (entry->hash == hash &&
            scm_is_truthy(scm_call(table->comparator->equal, 2, key, entry->key))) {
            break;
        }
        slot = &entry->next;
    }
    return slot;
}

static void hash_table_grow(scm_hash_table_t *table) {
    if (table->capacity > SIZE_MAX / sizeof(*table->buckets) / 2) {
        hash_table_error("hash-table-set!", "table capacity exceeded");
    }
    size_t capacity = table->capacity * 2;
    hash_entry_t **buckets = scm_alloc(capacity * sizeof(*buckets));
    for (size_t i = 0; i < table->capacity; i++) {
        hash_entry_t *entry = table->buckets[i];
        while (entry) {
            hash_entry_t *next = entry->next;
            size_t index = entry->hash % capacity;
            entry->next = buckets[index];
            buckets[index] = entry;
            entry = next;
        }
    }
    scm_free(table->buckets);
    table->buckets = buckets;
    table->capacity = capacity;
}

scm_val scm_hash_table_ref_default(scm_val value, scm_val key, scm_val fallback) {
    const char *procedure = "hash-table-ref/default";
    scm_hash_table_t *table = get_hash_table(value, procedure);
    size_t hash = hash_table_key_hash(table, key, procedure);
    hash_entry_t *entry = *hash_table_find(table, key, hash);
    return entry ? entry->value : fallback;
}

scm_val scm_hash_table_contains(scm_val value, scm_val key) {
    const char *procedure = "hash-table-contains?";
    scm_hash_table_t *table = get_hash_table(value, procedure);
    size_t hash = hash_table_key_hash(table, key, procedure);
    return *hash_table_find(table, key, hash) ? SCM_TRUE : SCM_FALSE;
}

scm_val scm_hash_table_set(int argc, ...) {
    const char *procedure = "hash-table-set!";
    if (argc < 1 || argc % 2 == 0) {
        hash_table_error(procedure, "expected a hash table followed by key/value pairs");
    }
    va_list args;
    va_start(args, argc);
    scm_hash_table_t *table = get_hash_table(va_arg(args, scm_val), procedure);
    for (int i = 1; i < argc; i += 2) {
        scm_val key = va_arg(args, scm_val);
        scm_val value = va_arg(args, scm_val);
        size_t hash = hash_table_key_hash(table, key, procedure);
        hash_entry_t *entry = *hash_table_find(table, key, hash);
        if (!entry) {
            if (table->count == table->capacity) hash_table_grow(table);
            size_t index = hash % table->capacity;
            entry = scm_alloc(sizeof(*entry));
            entry->hash = hash;
            entry->next = table->buckets[index];
            table->buckets[index] = entry;
            table->count++;
        }
        entry->key = key;
        entry->value = value;
    }
    va_end(args);
    return SCM_VOID;
}

scm_val scm_hash_table_delete(int argc, ...) {
    const char *procedure = "hash-table-delete!";
    if (argc < 1) hash_table_error(procedure, "expected a hash table");
    va_list args;
    va_start(args, argc);
    scm_hash_table_t *table = get_hash_table(va_arg(args, scm_val), procedure);
    int removed = 0;
    for (int i = 1; i < argc; i++) {
        scm_val key = va_arg(args, scm_val);
        size_t hash = hash_table_key_hash(table, key, procedure);
        hash_entry_t **slot = hash_table_find(table, key, hash);
        if (*slot) {
            hash_entry_t *entry = *slot;
            *slot = entry->next;
            scm_free(entry);
            table->count--;
            removed++;
        }
    }
    va_end(args);
    return scm_from_fixnum(removed);
}

void scm_init(void) {
#ifdef PSCM_USE_BOEHM_GC
    // Initialize Boehm GC
    GC_INIT();
#endif
    memset(symbol_table, 0, sizeof(symbol_table));
    // Initialize standard ports
    scm_stdin_port = scm_make_port(stdin, SCM_PORT_INPUT | SCM_PORT_TEXTUAL, "<stdin>");
    scm_stdout_port = scm_make_port(stdout, SCM_PORT_OUTPUT | SCM_PORT_TEXTUAL, "<stdout>");
    scm_stderr_port = scm_make_port(stderr, SCM_PORT_OUTPUT | SCM_PORT_TEXTUAL, "<stderr>");
}

void scm_shutdown(void) {
#ifdef PSCM_USE_BOEHM_GC
    // Run final garbage collection
    GC_gcollect();
#endif
    // Note: We don't explicitly free memory - GC handles it or we leak (acceptable for short programs)
}

// Pair operations
scm_val scm_cons(scm_val car, scm_val cdr) {
    scm_pair_t *pair = scm_session_object(sizeof(scm_pair_t), trace_object, NULL);
    pair->header.type = SCM_TYPE_PAIR;
    pair->header.size = sizeof(scm_pair_t);
    pair->car = car;
    pair->cdr = cdr;
    return scm_from_ptr(pair);
}

scm_val scm_car(scm_val v) {
    if (!scm_is_pair(v)) {
        scm_runtime_error("car: not a pair\n");
    }
    scm_pair_t *pair = (scm_pair_t *)scm_to_ptr(v);
    return pair->car;
}

scm_val scm_cdr(scm_val v) {
    if (!scm_is_pair(v)) {
        scm_runtime_error("cdr: not a pair\n");
    }
    scm_pair_t *pair = (scm_pair_t *)scm_to_ptr(v);
    return pair->cdr;
}

void scm_set_car(scm_val v, scm_val val) {
    if (!scm_is_pair(v)) {
        scm_runtime_error("set-car!: not a pair\n");
    }
    scm_pair_t *pair = (scm_pair_t *)scm_to_ptr(v);
    pair->car = val;
}

void scm_set_cdr(scm_val v, scm_val val) {
    if (!scm_is_pair(v)) {
        scm_runtime_error("set-cdr!: not a pair\n");
    }
    scm_pair_t *pair = (scm_pair_t *)scm_to_ptr(v);
    pair->cdr = val;
}

// String
scm_val scm_string_buffer(size_t characters) {
    if (characters > (UINT32_MAX - sizeof(scm_string_t) - 1) / 4) scm_runtime_error("string too large");
    size_t bytes = sizeof(scm_string_t) + 4 * characters + 1;
    scm_string_t *str = scm_alloc(bytes);
    str->header = (scm_header_t){.type = SCM_TYPE_STRING, .size = (uint32_t)bytes};
    str->length = 0;
    str->data[0] = 0;
    return scm_from_ptr(str);
}

scm_val scm_make_string(const char *s, size_t len) {
    size_t count = 0;
    for (size_t i = 0; i < len; count++) {
        uint32_t cp;
        unsigned width = utf8_decode(s + i, len - i, &cp);
        if (!width) scm_runtime_error("invalid UTF-8 string");
        i += width;
    }
    scm_val value = scm_string_buffer(count);
    scm_string_t *str = scm_to_ptr(value);
    if (len) memcpy(str->data, s, len);
    str->data[len] = 0;
    str->length = len;
    return value;
}

// Symbol interning
scm_val scm_intern(const char *name, size_t len) {
    uint32_t hash = hash_string(name, len);
    uint32_t idx = hash % SYMBOL_TABLE_SIZE;

    // Linear probing
    for (uint32_t i = 0; i < SYMBOL_TABLE_SIZE; i++) {
        uint32_t probe = (idx + i) % SYMBOL_TABLE_SIZE;
        scm_val *symbols = active_session ? active_session->symbols : symbol_table;
        scm_val entry = symbols[probe];

        if (entry == 0) {
            // Empty slot, create new symbol
            scm_symbol_t *sym = scm_alloc(sizeof(scm_symbol_t) + len + 1);
            sym->header.type = SCM_TYPE_SYMBOL;
            sym->header.size = sizeof(scm_symbol_t) + len + 1;
            sym->length = len;
            sym->hash = hash;
            memcpy(sym->name, name, len);
            sym->name[len] = '\0';
            scm_val result = scm_from_ptr(sym);
            symbols[probe] = result;
            return result;
        }

        if (scm_is_symbol(entry)) {
            scm_symbol_t *sym = (scm_symbol_t *)scm_to_ptr(entry);
            if (sym->length == len && memcmp(sym->name, name, len) == 0) {
                return entry;
            }
        }
    }

    scm_runtime_error("Symbol table full\n");
}

scm_val scm_make_symbol(const char *s, size_t len) {
    return scm_intern(s, len);
}

// Flonum
scm_val scm_make_flonum(double d) {
    scm_flonum_t *f = scm_alloc(sizeof(scm_flonum_t));
    f->header.type = SCM_TYPE_FLONUM;
    f->header.size = sizeof(scm_flonum_t);
    f->value = d;
    return scm_from_ptr(f);
}

typedef struct {
    uint32_t first, last;
    int32_t delta[3];
    unsigned flags;
    int digit_zero;
} unicode_range_t;
typedef struct {
    uint32_t cp;
    unicode_case_t mode;
    unsigned count;
    uint32_t mapped[3];
} unicode_expansion_t;
#include "unicode_tables.inc"

static const unicode_range_t *find_range(uint32_t cp) {
    size_t lo = 0, hi = sizeof(unicode_ranges) / sizeof(*unicode_ranges);
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        const unicode_range_t *r = &unicode_ranges[mid];
        if (cp < r->first)
            hi = mid;
        else if (cp > r->last)
            lo = mid + 1;
        else
            return r;
    }
    return NULL;
}
unsigned unicode_properties(uint32_t cp) {
    const unicode_range_t *r = find_range(cp);
    return r ? r->flags : 0;
}
int unicode_digit_value(uint32_t cp) {
    const unicode_range_t *r = find_range(cp);
    return r && r->digit_zero >= 0 ? (int)cp - r->digit_zero : -1;
}
uint32_t unicode_simple_case(uint32_t cp, unicode_case_t mode) {
    const unicode_range_t *r = find_range(cp);
    return r ? (uint32_t)((int32_t)cp + r->delta[mode]) : cp;
}
unsigned unicode_full_case(uint32_t cp, unicode_case_t mode, uint32_t out[3]) {
    size_t lo = 0, hi = sizeof(unicode_expansions) / sizeof(*unicode_expansions);
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        const unicode_expansion_t *e = &unicode_expansions[mid];
        if (cp < e->cp || (cp == e->cp && mode < e->mode))
            hi = mid;
        else if (cp > e->cp || mode != e->mode)
            lo = mid + 1;
        else {
            memcpy(out, e->mapped, e->count * sizeof(*out));
            return e->count;
        }
    }
    out[0] = unicode_simple_case(cp, mode);
    return 1;
}

// Character
scm_val scm_make_char(uint32_t c) {
    if (!unicode_scalar(c)) scm_runtime_error("invalid Unicode scalar");
    scm_char_t *ch = scm_alloc(sizeof(scm_char_t));
    ch->header.type = SCM_TYPE_CHAR;
    ch->header.size = sizeof(scm_char_t);
    ch->codepoint = c;
    return scm_from_ptr(ch);
}

// Vector
scm_val scm_make_vector(size_t len, scm_val fill) {
    if (len > (UINT32_MAX - sizeof(scm_vector_t)) / sizeof(scm_val)) scm_runtime_error("vector too large");
    scm_vector_t *vec = scm_session_object(sizeof(scm_vector_t) + len * sizeof(scm_val), trace_object, NULL);
    vec->header.type = SCM_TYPE_VECTOR;
    vec->header.size = sizeof(scm_vector_t) + len * sizeof(scm_val);
    vec->length = len;
    for (size_t i = 0; i < len; i++) {
        vec->elements[i] = fill;
    }
    return scm_from_ptr(vec);
}

scm_val scm_make_bytevector(size_t len, uint8_t fill) {
    if (len > UINT32_MAX - sizeof(scm_bytevector_t)) scm_runtime_error("bytevector too large");
    scm_bytevector_t *bv = scm_alloc(sizeof(scm_bytevector_t) + len);
    bv->header.type = SCM_TYPE_BYTEVEC;
    bv->header.size = sizeof(scm_bytevector_t) + len;
    bv->length = len;
    memset(bv->data, fill, len);
    return scm_from_ptr(bv);
}

// Port
scm_val scm_stdin_port = SCM_VOID;
scm_val scm_stdout_port = SCM_VOID;
scm_val scm_stderr_port = SCM_VOID;

scm_val scm_current_input_port(void) {
    return active_session ? active_session->input_port : scm_stdin_port;
}

scm_val scm_current_output_port(void) {
    return active_session ? active_session->output_port : scm_stdout_port;
}

scm_val scm_current_error_port(void) {
    return active_session ? active_session->error_port : scm_stderr_port;
}

static void dispose_port(void *data) {
    scm_port_t *p = data;
    if (p->file && !p->closed && !(p->flags & SCM_PORT_BORROWED)) fclose(p->file);
}

scm_val scm_make_port(FILE *file, uint8_t flags, const char *name) {
    size_t length = name ? strlen(name) + 1 : 0;
    scm_port_t *port = scm_session_object(sizeof(*port) + length, trace_object, dispose_port);
    port->header.type = SCM_TYPE_PORT;
    port->header.size = sizeof(scm_port_t);
    port->file = file;
    port->flags = flags;
    port->closed = 0;
    port->name = length ? (char *)(port + 1) : NULL;
    if (length) memcpy(port->name, name, length);
    return scm_from_ptr(port);
}

void scm_exact_range_error(void) {
    scm_runtime_error("exact number out of range\n");
}

static uint64_t magnitude64(int64_t n) {
    return n < 0 ? 0 - (uint64_t)n : (uint64_t)n;
}

scm_val scm_pack_magnitude(int integer, int64_t coefficient, const uint32_t *limbs, size_t count) {
    size_t size = sizeof(scm_big_t) + count * sizeof(*limbs);
    scm_big_t *object = scm_session_object(size, NULL, NULL);
    object->header = (scm_header_t){.type = integer ? SCM_TYPE_BIGNUM : SCM_TYPE_WIDE_RATIO, .size = size};
    object->coefficient = coefficient;
    memcpy(object->limb, limbs, count * sizeof(*limbs));
    return scm_from_ptr(object);
}

scm_val scm_try_make_rational(int64_t numerator, int64_t denominator) {
    if (denominator == 0) return SCM_FALSE;

    uint64_t n = magnitude64(numerator);
    uint64_t d = magnitude64(denominator);
    uint64_t a = n;
    uint64_t b = d;
    while (b != 0) {
        uint64_t rest = a % b;
        a = b;
        b = rest;
    }
    n /= a;
    d /= a;
    int negative = (numerator < 0) != (denominator < 0);
    uint64_t limit = negative ? magnitude64(SCM_FIXNUM_MIN) : SCM_FIXNUM_MAX;
    if (n > limit || d > SCM_FIXNUM_MAX) {
        if (d != 1 && n > limit) return SCM_FALSE;
        uint64_t wide = d == 1 ? n : d;
        int64_t coefficient = d == 1 ? 1 : (int64_t)n;
        uint32_t limbs[] = {(uint32_t)wide, (uint32_t)(wide >> 32)};
        return scm_pack_magnitude(d == 1, negative ? -coefficient : coefficient, limbs, 2);
    }
    numerator = negative ? -(int64_t)n : (int64_t)n;
    denominator = (int64_t)d;
    if (denominator == 1) return scm_from_fixnum(numerator);

    scm_rational_t *rat = scm_alloc(sizeof(scm_rational_t));
    rat->header.type = SCM_TYPE_RATIONAL;
    rat->header.size = sizeof(scm_rational_t);
    rat->numerator = numerator;
    rat->denominator = denominator;
    return scm_from_ptr(rat);
}

scm_val scm_make_rational(int64_t numerator, int64_t denominator) {
    if (denominator == 0) {
        scm_runtime_error("make-rational: division by zero\n");
    }
    scm_val value = scm_try_make_rational(numerator, denominator);
    if (scm_is_false(value)) scm_exact_range_error();
    return value;
}

// Complex number
scm_val scm_make_complex(scm_val real, scm_val imag) {
    // If imaginary part is exactly 0, return just the real part
    if (scm_is_fixnum(imag) && scm_to_fixnum(imag) == 0) {
        return real;
    }
    scm_complex_t *cplx = scm_session_object(sizeof(scm_complex_t), trace_object, NULL);
    cplx->header.type = SCM_TYPE_COMPLEX;
    cplx->header.size = sizeof(scm_complex_t);
    cplx->real = real;
    cplx->imag = imag;
    return scm_from_ptr(cplx);
}

// Closure
scm_val scm_make_closure(void *code, size_t num_free) {
    scm_closure_t *clos = scm_session_object(sizeof(scm_closure_t) + num_free * sizeof(scm_val), trace_object, NULL);
    clos->header.type = SCM_TYPE_CLOSURE;
    clos->header.size = sizeof(scm_closure_t) + num_free * sizeof(scm_val);
    clos->code = code;
    clos->num_free = (uint32_t)num_free;
    return scm_from_ptr(clos);
}

scm_val scm_make_compiled_proc(scm_compiled_proc_t code, size_t num_free) {
    scm_val value = scm_make_closure(NULL, num_free);
    ((scm_closure_t *)scm_to_ptr(value))->compiled_proc = code;
    return value;
}

#include <stdarg.h>

// Allocate precisely the arguments retained across this tail call.
static scm_thunk_t *allocate_thunk(scm_val closure, size_t argc) {
    if (argc > (UINT32_MAX - sizeof(scm_thunk_t)) / sizeof(scm_val))
        scm_runtime_error("too many tail call arguments");
    size_t size = sizeof(scm_thunk_t) + argc * sizeof(scm_val);
    scm_thunk_t *thunk = scm_session_object(size, trace_object, NULL);
    thunk->header.type = SCM_TYPE_THUNK;
    thunk->header.size = (uint32_t)size;
    thunk->closure = closure;
    thunk->argc = argc;
    return thunk;
}

scm_val scm_bounce_call(scm_val closure, scm_val continuation, size_t argc, const scm_val *argv) {
    if (argc == SIZE_MAX) scm_runtime_error("too many tail call arguments");
    scm_thunk_t *call = allocate_thunk(closure, argc + 1);
    call->args[0] = continuation;
    if (argc) memcpy(call->args + 1, argv, argc * sizeof(*argv));
    return scm_from_ptr(call);
}

scm_val scm_bounce_n(scm_val closure, size_t argc, ...) {
    scm_thunk_t *thunk = allocate_thunk(closure, argc);
    va_list ap;
    va_start(ap, argc);
    for (size_t i = 0; i < argc; i++) thunk->args[i] = va_arg(ap, scm_val);
    va_end(ap);
    return scm_from_ptr(thunk);
}

scm_val scm_bounce(scm_val closure, scm_val arg0) {
    return scm_bounce_n(closure, 1, arg0);
}

scm_val scm_bounce2(scm_val closure, scm_val arg0, scm_val arg1) {
    return scm_bounce_n(closure, 2, arg0, arg1);
}

scm_val scm_bounce3(scm_val closure, scm_val arg0, scm_val arg1, scm_val arg2) {
    return scm_bounce_n(closure, 3, arg0, arg1, arg2);
}

// Invoke a closure directly with an array of arguments
scm_val scm_invoke(scm_val closure, size_t argc, scm_val *argv) {
    if (!scm_is_closure(closure)) {
        scm_runtime_error("invoke: not a procedure\n");
    }

    scm_closure_t *clos = (scm_closure_t *)scm_to_ptr(closure);
    if (clos->compiled_proc) {
        if (!argc) scm_runtime_error("invoke: missing return continuation");
        return clos->compiled_proc(closure, argv[0], argc - 1, argv + 1);
    }
    if (clos->array_proc) {
        if (!argc || !scm_is_closure(argv[0])) scm_runtime_error("invoke: missing return continuation");
        scm_val value = clos->array_proc(clos->array_data, argc - 1, argv + 1);
        return scm_bounce(argv[0], value);
    }
    // Generated closures have fixed C prototypes. Match the actual argument count.
    switch (argc) {
        case 0: {
            typedef scm_val (*entry)(scm_val);
            return ((entry)clos->code)(closure);
        }
        case 1: {
            typedef scm_val (*entry)(scm_val, scm_val);
            return ((entry)clos->code)(closure, argv[0]);
        }
        case 2: {
            typedef scm_val (*entry)(scm_val, scm_val, scm_val);
            return ((entry)clos->code)(closure, argv[0], argv[1]);
        }
        case 3: {
            typedef scm_val (*entry)(scm_val, scm_val, scm_val, scm_val);
            return ((entry)clos->code)(closure, argv[0], argv[1], argv[2]);
        }
        case 4: {
            typedef scm_val (*entry)(scm_val, scm_val, scm_val, scm_val, scm_val);
            return ((entry)clos->code)(closure, argv[0], argv[1], argv[2], argv[3]);
        }
        case 5: {
            typedef scm_val (*entry)(scm_val, scm_val, scm_val, scm_val, scm_val, scm_val);
            return ((entry)clos->code)(closure, argv[0], argv[1], argv[2], argv[3], argv[4]);
        }
        case 6: {
            typedef scm_val (*entry)(scm_val, scm_val, scm_val, scm_val, scm_val, scm_val, scm_val);
            return ((entry)clos->code)(closure, argv[0], argv[1], argv[2], argv[3], argv[4], argv[5]);
        }
        case 7: {
            typedef scm_val (*entry)(scm_val, scm_val, scm_val, scm_val, scm_val, scm_val, scm_val, scm_val);
            return ((entry)clos->code)(closure, argv[0], argv[1], argv[2], argv[3], argv[4], argv[5], argv[6]);
        }
        case 8: {
            typedef scm_val (*entry)(scm_val, scm_val, scm_val, scm_val, scm_val, scm_val, scm_val, scm_val, scm_val);
            return ((entry)clos->code)(closure, argv[0], argv[1], argv[2], argv[3], argv[4], argv[5], argv[6], argv[7]);
        }
        case 9: {
            typedef scm_val (*entry)(scm_val, scm_val, scm_val, scm_val, scm_val, scm_val, scm_val, scm_val, scm_val, scm_val);
            return ((entry)clos->code)(closure, argv[0], argv[1], argv[2], argv[3], argv[4], argv[5], argv[6], argv[7], argv[8]);
        }
        case 10: {
            typedef scm_val (*entry)(scm_val, scm_val, scm_val, scm_val, scm_val, scm_val, scm_val, scm_val, scm_val, scm_val, scm_val);
            return ((entry)clos->code)(closure, argv[0], argv[1], argv[2], argv[3], argv[4], argv[5], argv[6], argv[7], argv[8], argv[9]);
        }
        case 11: {
            typedef scm_val (*entry)(scm_val, scm_val, scm_val, scm_val, scm_val, scm_val, scm_val, scm_val, scm_val, scm_val, scm_val, scm_val);
            return ((entry)clos->code)(closure, argv[0], argv[1], argv[2], argv[3], argv[4], argv[5], argv[6], argv[7], argv[8], argv[9], argv[10]);
        }
        case 12: {
            typedef scm_val (*entry)(scm_val, scm_val, scm_val, scm_val, scm_val, scm_val, scm_val, scm_val, scm_val, scm_val, scm_val, scm_val, scm_val);
            return ((entry)clos->code)(closure, argv[0], argv[1], argv[2], argv[3], argv[4], argv[5], argv[6], argv[7], argv[8], argv[9], argv[10], argv[11]);
        }
        default:
            scm_runtime_error("invoke: unsupported arity %zu\n", argc);
    }
}

// Trampoline - execute thunks until a value is returned
scm_val scm_trampoline(scm_val v) {
    while (scm_is_thunk(v)) {
        scm_thunk_t *thunk = (scm_thunk_t *)scm_to_ptr(v);
        v = scm_invoke(thunk->closure, thunk->argc, thunk->args);

        // Check for escape after each invoke - if escape continuation was called,
        // discard current result and bounce to escape target instead
        if (scm_control()->escaping) {
            scm_control()->escaping = 0;
            scm_control()->escaped = 1;  // Mark that escape happened
            v = scm_bounce(scm_control()->escape_target, scm_control()->escape_value);
            // Continue loop - v is now a thunk to the escape continuation
        }
    }
    return v;
}

// Identity continuation - just returns its argument (used for non-tail calls)
// This is a special "halt" continuation that terminates the trampoline.
// When bounced to with scm_bounce(identity_k, value), it's called as identity(closure, value)
static scm_val _identity_cont_code(scm_val _closure, scm_val _v) {
    (void)_closure;
    return _v;  // Return value directly, not a thunk - this exits the trampoline
}

scm_val scm_identity_cont(void) {
    if (scm_control()->identity == 0) {
        scm_control()->identity = scm_make_closure((void*)_identity_cont_code, 0);
    }
    return scm_control()->identity;
}

// Escape continuation wrapper for call/cc
// When user calls (k value), this is treated as regular CPS call: k(closure, _k, value)
// But we want to bounce to the real escape continuation with just the value
// The real escape continuation is stored in free_vars[0]
static scm_val _escape_cont_wrapper(scm_val _closure, scm_val _k, scm_val _v) {
    (void)_k;  // Ignore the caller's continuation - we're escaping!
    scm_val real_k = ((scm_closure_t *)scm_to_ptr(_closure))->free_vars[0];
    // Set escape flag - trampoline will check this and redirect
    scm_control()->escaping = 1;
    scm_control()->escape_value = _v;
    scm_control()->escape_target = real_k;
    return _v;  // Return value directly (will be ignored due to escape)
}

// Create an escape continuation wrapper for call/cc
scm_val scm_make_escape_cont(scm_val k) {
    scm_val wrapper = scm_make_closure((void*)_escape_cont_wrapper, 1);
    ((scm_closure_t *)scm_to_ptr(wrapper))->free_vars[0] = k;
    return wrapper;
}

scm_val scm_make_array_proc(scm_array_proc_t procedure, void *data) {
    scm_val value = scm_make_closure(NULL, 0);
    scm_closure_t *closure = scm_to_ptr(value);
    closure->array_proc = procedure;
    closure->array_data = data;
    return value;
}

// Call a CPS closure with arguments (passes identity continuation, trampolines result).
scm_val scm_call_array(scm_val closure, size_t argc, const scm_val *argv) {
    // Clear escape flag at start of each call
    scm_control()->escaped = 0;

    if (!scm_is_closure(closure)) {
        scm_runtime_error("call: not a procedure\n");
    }

    scm_closure_t *clos = (scm_closure_t *)scm_to_ptr(closure);
    if (clos->array_proc) return clos->array_proc(clos->array_data, argc, argv);
    if (clos->compiled_proc)
        return scm_trampoline(clos->compiled_proc(closure, scm_identity_cont(), argc, argv));
    scm_val arguments[9];
    if (argc >= sizeof(arguments) / sizeof(*arguments))
        scm_runtime_error("call: unsupported arity %zu\n", argc);
    arguments[0] = scm_identity_cont();
    if (argc) memcpy(arguments + 1, argv, argc * sizeof(*argv));
    scm_val result = scm_invoke(closure, argc + 1, arguments);
    return scm_trampoline(result);
}

scm_val scm_call(scm_val closure, size_t argc, ...) {
    scm_val argv[14];
    if (argc > sizeof(argv) / sizeof(*argv)) {
        scm_runtime_error("call: too many arguments (max 14)\n");
    }
    va_list args;
    va_start(args, argc);
    for (size_t i = 0; i < argc; i++) argv[i] = va_arg(args, scm_val);
    va_end(args);
    return scm_call_array(closure, argc, argv);
}

// Multiple values support
scm_val scm_make_values_array(size_t count, const scm_val *values) {
    if (count == 1) return values[0];
    if (count > SCM_VALUES_MAX)
        scm_runtime_error("values: too many values (%zu, max %d)\n", count, SCM_VALUES_MAX);
    scm_values_t *result = scm_session_object(sizeof(*result), trace_object, NULL);
    result->header = (scm_header_t){.type = SCM_TYPE_VALUES, .size = sizeof(*result)};
    result->count = (uint8_t)count;
    if (count) memcpy(result->values, values, count * sizeof(*values));
    return scm_from_ptr(result);
}

scm_val scm_make_values_n(size_t count, ...) {
    if (count > SCM_VALUES_MAX)
        scm_runtime_error("values: too many values (%zu, max %d)\n", count, SCM_VALUES_MAX);
    scm_val values[SCM_VALUES_MAX];
    va_list ap;
    va_start(ap, count);
    for (size_t i = 0; i < count; i++) values[i] = va_arg(ap, scm_val);
    va_end(ap);
    return scm_make_values_array(count, values);
}

size_t scm_values_count(scm_val result) {
    return scm_is_values(result) ? ((scm_values_t *)scm_to_ptr(result))->count : 1;
}

int scm_values_ref(scm_val result, size_t index, scm_val *value) {
    if (index >= scm_values_count(result)) return 0;
    *value = scm_is_values(result) ? ((scm_values_t *)scm_to_ptr(result))->values[index] : result;
    return 1;
}

static scm_val receive_values(scm_val self, scm_val result) {
    scm_closure_t *receiver = scm_to_ptr(self);
    if (!scm_is_values(result))
        return scm_bounce_call(receiver->free_vars[0], receiver->free_vars[1], 1, &result);
    scm_values_t *values = scm_to_ptr(result);
    return scm_bounce_call(receiver->free_vars[0], receiver->free_vars[1], values->count, values->values);
}

scm_val scm_bounce_with_values(scm_val producer, scm_val consumer, scm_val continuation) {
    scm_val value = scm_make_closure((void *)receive_values, 2);
    scm_closure_t *receiver = scm_to_ptr(value);
    receiver->free_vars[0] = consumer;
    receiver->free_vars[1] = continuation;
    return scm_bounce(producer, value);
}

scm_val scm_call_with_values(scm_val producer, scm_val consumer) {
    scm_val result = scm_call_array(producer, 0, NULL);
    if (!scm_is_values(result)) return scm_call_array(consumer, 1, &result);
    scm_values_t *values = scm_to_ptr(result);
    return scm_call_array(consumer, values->count, values->values);
}
