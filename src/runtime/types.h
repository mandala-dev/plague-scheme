#ifndef PSCM_TYPES_H
#define PSCM_TYPES_H

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Value representation using tagged pointers (64-bit)
 *
 * Tag scheme (low 3 bits):
 *   000 - Fixnum (62-bit signed, shifted left 2 bits actually, or we use low bit)
 *   001 - Pair pointer
 *   010 - Closure pointer
 *   011 - Other heap object pointer
 *   100 - Immediate (special values)
 *
 * For simplicity in Phase 1, we use a simpler scheme:
 *   Low bit 0: Fixnum (shift right 1 to get value)
 *   Low bit 1: Pointer (mask off low bit)
 *
 * Special immediates (when tagged as pointer but specific values):
 *   0x1 - nil (empty list)
 *   0x5 - #f (false)
 *   0x9 - #t (true)
 *   0xD - undefined/void
 */

typedef uint64_t scm_val;

// Tag bits
#define SCM_TAG_MASK     0x7ULL
#define SCM_TAG_FIXNUM   0x0ULL  // xxx0 - fixnum (low bit = 0)
#define SCM_TAG_PTR      0x1ULL  // xxx1 - pointer or immediate

// Pointer subtags (in the object header)
#define SCM_TYPE_PAIR     0
#define SCM_TYPE_CLOSURE  1
#define SCM_TYPE_STRING   2
#define SCM_TYPE_SYMBOL   3
#define SCM_TYPE_VECTOR   4
#define SCM_TYPE_BYTEVEC  5
#define SCM_TYPE_FLONUM   6
#define SCM_TYPE_BIGNUM   7
#define SCM_TYPE_PORT     8
#define SCM_TYPE_CHAR     9
#define SCM_TYPE_THUNK   10  // For CPS trampolining
#define SCM_TYPE_VALUES  11  // Multiple values
#define SCM_TYPE_RATIONAL 12 // Exact rational (numerator/denominator)
#define SCM_TYPE_COMPLEX  13 // Complex number (real/imaginary)
#define SCM_TYPE_COMPARATOR 15
#define SCM_TYPE_HASH_TABLE 16
#define SCM_TYPE_RECORD 17
#define SCM_TYPE_RECORD_TYPE 18
#define SCM_TYPE_PROMISE 19
#define SCM_TYPE_ENVIRONMENT 20
#define SCM_TYPE_WIDE_RATIO 21

// Immediate values (odd numbers that aren't valid pointers)
#define SCM_NIL          ((scm_val)0x1ULL)
#define SCM_FALSE        ((scm_val)0x5ULL)
#define SCM_TRUE         ((scm_val)0x9ULL)
#define SCM_VOID         ((scm_val)0xDULL)
#define SCM_EOF          ((scm_val)0x11ULL)

#define SCM_UNINITIALIZED ((scm_val)0x15ULL)
scm_val scm_initialized(scm_val value);

// Fixnum operations
#define SCM_FIXNUM_MAX   ((int64_t)0x3FFFFFFFFFFFFFFFLL)
#define SCM_FIXNUM_MIN   ((int64_t)-0x4000000000000000LL)

static inline int scm_is_fixnum(scm_val v) {
    return (v & 1) == 0;
}

static inline int64_t scm_to_fixnum(scm_val v) {
    return ((int64_t)v) >> 1;
}

void scm_exact_range_error(void);

static inline scm_val scm_from_fixnum(int64_t n) {
    if (n < SCM_FIXNUM_MIN || n > SCM_FIXNUM_MAX) scm_exact_range_error();
    return (scm_val)n << 1;
}

// Immediate checks
static inline int scm_is_nil(scm_val v) {
    return v == SCM_NIL;
}

static inline int scm_is_false(scm_val v) {
    return v == SCM_FALSE;
}

static inline int scm_is_true(scm_val v) {
    return v == SCM_TRUE;
}

static inline int scm_is_boolean(scm_val v) {
    return v == SCM_TRUE || v == SCM_FALSE;
}

static inline int scm_is_void(scm_val v) {
    return v == SCM_VOID;
}

// Truthy check (everything except #f is true in Scheme)
static inline int scm_is_truthy(scm_val v) {
    return v != SCM_FALSE;
}

// Pointer operations
static inline int scm_is_ptr(scm_val v) {
    return (v & 1) == 1 && v > SCM_UNINITIALIZED;
}

// Heap object header
typedef struct {
    uint8_t type;
    uint8_t flags;
    uint16_t reserved;
    uint32_t size;  // Size in bytes (for GC)
} scm_header_t;

// Get pointer from tagged value
static inline void *scm_to_ptr(scm_val v) {
    return (void *)(v & ~1ULL);
}

// Tag a pointer
static inline scm_val scm_from_ptr(void *p) {
    return ((scm_val)p) | 1ULL;
}

// Get type of heap object
static inline int scm_ptr_type(scm_val v) {
    scm_header_t *h = (scm_header_t *)scm_to_ptr(v);
    return h->type;
}

// Pair structure
typedef struct {
    scm_header_t header;
    scm_val car;
    scm_val cdr;
} scm_pair_t;

static inline int scm_is_pair(scm_val v) {
    return scm_is_ptr(v) && scm_ptr_type(v) == SCM_TYPE_PAIR;
}

typedef scm_val (*scm_array_proc_t)(void *data, size_t argc, const scm_val *argv);

typedef scm_val (*scm_compiled_proc_t)(scm_val self, scm_val continuation, size_t argc, const scm_val *argv);

// Closure structure
typedef struct {
    scm_header_t header;
    void *code;           // Function pointer
    scm_array_proc_t array_proc;
    scm_compiled_proc_t compiled_proc;
    void *array_data;
    uint32_t num_free;    // Number of free variables
    scm_val free_vars[];  // Captured variables
} scm_closure_t;

static inline int scm_is_closure(scm_val v) {
    return scm_is_ptr(v) && scm_ptr_type(v) == SCM_TYPE_CLOSURE;
}

// Thunk structure - represents a pending tail call for trampolining
typedef struct {
    scm_header_t header;
    scm_val closure;                   // Closure to call
    size_t argc;
    scm_val args[];                    // Arguments (first is continuation k)
} scm_thunk_t;

static inline int scm_is_thunk(scm_val v) {
    return scm_is_ptr(v) && scm_ptr_type(v) == SCM_TYPE_THUNK;
}

// Multiple values structure (for values/call-with-values)
#define SCM_VALUES_MAX 16
typedef struct {
    scm_header_t header;
    uint8_t count;                   // Number of values
    scm_val values[SCM_VALUES_MAX];  // The values
} scm_values_t;

static inline int scm_is_values(scm_val v) {
    return scm_is_ptr(v) && scm_ptr_type(v) == SCM_TYPE_VALUES;
}

// UTF-8 bytes and Unicode scalar count. Storage permits width-changing mutation.
typedef struct {
    scm_header_t header;
    size_t length;
    char data[];
} scm_string_t;

// A mutable string reserves four bytes per scalar plus a trailing NUL.
// Derive its fixed character count while preserving the public UTF-8 data layout.
static inline size_t scm_string_characters(const scm_string_t *s) {
    return (s->header.size - sizeof(*s) - 1) / 4;
}

static inline int scm_is_string(scm_val v) {
    return scm_is_ptr(v) && scm_ptr_type(v) == SCM_TYPE_STRING;
}

// Symbol structure (interned strings)
typedef struct {
    scm_header_t header;
    size_t length;
    uint32_t hash;
    char name[];
} scm_symbol_t;

static inline int scm_is_symbol(scm_val v) {
    return scm_is_ptr(v) && scm_ptr_type(v) == SCM_TYPE_SYMBOL;
}

// Vector structure
typedef struct {
    scm_header_t header;
    size_t length;
    scm_val elements[];
} scm_vector_t;

static inline int scm_is_vector(scm_val v) {
    return scm_is_ptr(v) && scm_ptr_type(v) == SCM_TYPE_VECTOR;
}

// Bytevector structure
typedef struct {
    scm_header_t header;
    size_t length;
    uint8_t data[];
} scm_bytevector_t;

static inline int scm_is_bytevector(scm_val v) {
    return scm_is_ptr(v) && scm_ptr_type(v) == SCM_TYPE_BYTEVEC;
}

// Port structure
#define SCM_PORT_INPUT  1
#define SCM_PORT_OUTPUT 2
#define SCM_PORT_TEXTUAL 4
#define SCM_PORT_BINARY 8
#define SCM_PORT_BORROWED 16
#define SCM_PORT_STRING 32

typedef struct {
    scm_header_t header;
    FILE *file;
    uint8_t flags;
    uint8_t closed;
    char *storage;
    size_t length, capacity, position;
    unsigned char unread[4];
    unsigned unread_count;
    int fold_case;
    char *name;  // File name for error messages
} scm_port_t;

static inline int scm_is_port(scm_val v) {
    return scm_is_ptr(v) && scm_ptr_type(v) == SCM_TYPE_PORT;
}

static inline int scm_is_input_port(scm_val v) {
    if (!scm_is_port(v)) return 0;
    scm_port_t *p = (scm_port_t *)scm_to_ptr(v);
    return (p->flags & SCM_PORT_INPUT) != 0;
}

static inline int scm_is_output_port(scm_val v) {
    if (!scm_is_port(v)) return 0;
    scm_port_t *p = (scm_port_t *)scm_to_ptr(v);
    return (p->flags & SCM_PORT_OUTPUT) != 0;
}

// Flonum (boxed double)
typedef struct {
    scm_header_t header;
    double value;
} scm_flonum_t;

static inline int scm_is_flonum(scm_val v) {
    return scm_is_ptr(v) && scm_ptr_type(v) == SCM_TYPE_FLONUM;
}

// Character (boxed for simplicity in Phase 1)
typedef struct {
    scm_header_t header;
    uint32_t codepoint;
} scm_char_t;

static inline int scm_is_char(scm_val v) {
    return scm_is_ptr(v) && scm_ptr_type(v) == SCM_TYPE_CHAR;
}

// Rational number (exact fraction: numerator/denominator as fixnums)
// Note: stored in lowest terms, denominator always positive
typedef struct {
    scm_header_t header;
    int64_t numerator;
    int64_t denominator;
} scm_rational_t;

static inline int scm_is_rational(scm_val v) {
    return scm_is_ptr(v) && scm_ptr_type(v) == SCM_TYPE_RATIONAL;
}

// Complex number (real + imaginary parts)
// Parts can be fixnum, flonum, or rational
typedef struct {
    scm_header_t header;
    scm_val real;
    scm_val imag;
} scm_complex_t;

static inline int scm_is_complex(scm_val v) {
    return scm_is_ptr(v) && scm_ptr_type(v) == SCM_TYPE_COMPLEX;
}

// Extended exact values store a magnitude inline. For a ratio the magnitude
// is the denominator and coefficient is the signed fixnum-sized numerator.
typedef struct {
    scm_header_t header;
    int64_t coefficient;
    uint32_t limb[];
} scm_big_t;
static inline int scm_is_bigint(scm_val v) {
    return scm_is_ptr(v) && scm_ptr_type(v) == SCM_TYPE_BIGNUM;
}
static inline int scm_is_wide_ratio(scm_val v) {
    return scm_is_ptr(v) && scm_ptr_type(v) == SCM_TYPE_WIDE_RATIO;
}
static inline int scm_is_extended(scm_val v) {
    return scm_is_bigint(v) || scm_is_wide_ratio(v);
}

// Check if value is any numeric type
static inline int scm_is_number(scm_val v) {
    if (scm_is_fixnum(v)) return 1;
    if (!scm_is_ptr(v)) return 0;
    int t = scm_ptr_type(v);
    return t == SCM_TYPE_BIGNUM || t == SCM_TYPE_WIDE_RATIO || t == SCM_TYPE_FLONUM || t == SCM_TYPE_RATIONAL || t == SCM_TYPE_COMPLEX;
}

// Check if value is a real number (not complex)
static inline int scm_is_real(scm_val v) {
    if (scm_is_fixnum(v)) return 1;
    if (!scm_is_ptr(v)) return 0;
    int t = scm_ptr_type(v);
    return t == SCM_TYPE_BIGNUM || t == SCM_TYPE_WIDE_RATIO || t == SCM_TYPE_FLONUM || t == SCM_TYPE_RATIONAL;
}

// Check if value is exact (fixnum or rational)
static inline int scm_is_exact(scm_val v) {
    if (scm_is_fixnum(v)) return 1;
    if (scm_is_rational(v) || scm_is_extended(v)) return 1;
    if (scm_is_complex(v)) {
        scm_complex_t *c = (scm_complex_t *)scm_to_ptr(v);
        return scm_is_exact(c->real) && scm_is_exact(c->imag);
    }
    return 0;
}

// Check if value is inexact (flonum or complex with inexact parts)
static inline int scm_is_inexact(scm_val v) {
    if (scm_is_flonum(v)) return 1;
    if (scm_is_complex(v)) {
        scm_complex_t *c = (scm_complex_t *)scm_to_ptr(v);
        return scm_is_inexact(c->real) || scm_is_inexact(c->imag);
    }
    return 0;
}

// Runtime initialization
void scm_init(void);
void scm_shutdown(void);

scm_val scm_make_comparator(scm_val type_test, scm_val equal, scm_val ordering, scm_val hash);
scm_val scm_string_hash(scm_val value);
scm_val scm_make_hash_table(scm_val comparator);
scm_val scm_hash_tablep(scm_val value);
scm_val scm_hash_table_ref_default(scm_val table, scm_val key, scm_val fallback);
scm_val scm_hash_table_contains(scm_val table, scm_val key);
scm_val scm_hash_table_set(int argc, ...);
scm_val scm_hash_table_delete(int argc, ...);

// Allocation (will use Boehm GC later)
scm_val scm_cons(scm_val car, scm_val cdr);
scm_val scm_car(scm_val pair);
scm_val scm_cdr(scm_val pair);
void scm_set_car(scm_val pair, scm_val val);
void scm_set_cdr(scm_val pair, scm_val val);

scm_val scm_string_buffer(size_t characters);
scm_val scm_make_string(const char *s, size_t len);
scm_val scm_make_symbol(const char *s, size_t len);
scm_val scm_make_flonum(double d);
scm_val scm_make_char(uint32_t c);
scm_val scm_make_vector(size_t len, scm_val fill);
scm_val scm_make_bytevector(size_t len, uint8_t fill);
// A successful open transfers ownership of a C stream to the runtime.
typedef struct {
    void *context;
    FILE *(*open)(void *, const char *path, const char *mode);
    int (*exists)(void *, const char *path);  // Boolean existence result.
    int (*remove)(void *, const char *path);  // Zero on success, like remove().
    double (*tai_seconds)(void *);
    int64_t (*jiffies)(void *);
    int64_t jiffies_per_second;
} scm_host_services_t;

scm_val scm_make_port(FILE *file, uint8_t flags, const char *name);
scm_val scm_make_rational(int64_t numerator, int64_t denominator);
scm_val scm_try_make_rational(int64_t numerator, int64_t denominator);

// Standard ports
extern scm_val scm_stdin_port;
extern scm_val scm_stdout_port;
extern scm_val scm_stderr_port;
scm_val scm_make_complex(scm_val real, scm_val imag);

// Symbol table (for interning)
scm_val scm_intern(const char *name, size_t len);

// Closure support
// Function pointer type for closure code
typedef scm_val (*scm_closure_func_t)(scm_val closure, ...);

scm_val scm_make_closure(void *code, size_t num_free);
scm_val scm_make_compiled_proc(scm_compiled_proc_t code, size_t num_free);
scm_val scm_call(scm_val closure, size_t argc, ...);
scm_val scm_make_array_proc(scm_array_proc_t procedure, void *data);
scm_val scm_call_array(scm_val closure, size_t argc, const scm_val *argv);

// CPS Trampolining support
// Create a thunk (pending tail call) - returns thunk, does NOT invoke
scm_val scm_bounce(scm_val closure, scm_val arg0);
scm_val scm_bounce2(scm_val closure, scm_val arg0, scm_val arg1);
scm_val scm_bounce3(scm_val closure, scm_val arg0, scm_val arg1, scm_val arg2);
scm_val scm_bounce_call(scm_val closure, scm_val continuation, size_t argc, const scm_val *argv);
scm_val scm_bounce_n(scm_val closure, size_t argc, ...);

// Invoke a closure directly (used by trampoline)
scm_val scm_invoke(scm_val closure, size_t argc, scm_val *args);

// Trampoline - execute thunks until a value is returned
scm_val scm_trampoline(scm_val thunk_or_value);

// Create an escape continuation wrapper for call/cc
scm_val scm_make_escape_cont(scm_val k);

// Multiple values support
// Create a values object with n values (variadic)
scm_val scm_make_values_n(size_t count, ...);
scm_val scm_make_values_array(size_t count, const scm_val *values);
size_t scm_values_count(scm_val result);
// Returns zero for an out-of-range index. Heap values are borrowed.
int scm_values_ref(scm_val result, size_t index, scm_val *value);
// Call-with-values: call producer, then apply consumer to the result(s)
scm_val scm_identity_cont(void);
scm_val scm_bounce_with_values(scm_val producer, scm_val consumer, scm_val continuation);
scm_val scm_call_with_values(scm_val producer, scm_val consumer);

#ifdef __cplusplus
}
#endif
#endif // PSCM_TYPES_H
