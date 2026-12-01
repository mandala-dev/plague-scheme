# Plague Scheme Embedding API

A C or C++ host can evaluate Scheme source in a persistent VM or link Scheme programs compiled to C.

## Persistent source evaluator

Link `plague_scheme_embed` and include `embed/eval.h`. Create a VM with
`pscm_vm_create`. Its borrowed FILE stream receives explicit Scheme output.
Call `pscm_eval(vm, filename, source, &result, &error)` with a NUL-terminated
source buffer. Later submissions see earlier definitions and mutations. On
`PSCM_INCOMPLETE`, append more input and resubmit the accumulated buffer.
Parsing completes before any form in a submission executes. A runtime
error preserves earlier effects. Read `error.message` after failure.

Use `pscm_register` to install a named native procedure with minimum and
maximum arities, function and context pointer. The VM copies the name and
borrows the context. The callback receives borrowed Scheme arguments,
checks their types before changing host state, and returns a Scheme value.
Call `pscm_fail` from C inside the callback to report an error. It unwinds
to the enclosing API boundary. Release temporary native resources before
raising an error and keep C++ destructors outside that unwind path.

Use `pscm_lookup` for named values. Use `pscm_retain` on any value,
including an anonymous closure received by a callback. Check for a null
handle on allocation failure, call the procedure with `pscm_call` and
`pscm_value(handle)`, then release the handle with `pscm_release`.
Use values and handles only with their originating VM. Destroying the VM
invalidates both. Use `pscm_with_vm` when C needs to construct heap
arguments with runtime constructors. Run the VM on one host thread.

Set an evaluator step limit with `pscm_vm_set_budget`. The default is
10,000 steps per outermost call, shared with nested Scheme calls from C.
Use `pscm_vm_set_interrupt` to poll a host cancellation flag between
evaluator steps. A nonzero poll result or an exhausted budget returns a
Scheme error. Native procedures run until they return or raise an error.

Call `pscm_vm_collect(vm)` between submissions or event deliveries to reclaim
unreachable objects. Retain each Scheme value that C needs across collection,
including values stored in a native context. A raw `scm_val` in host memory
does not keep the object alive. Collection returns zero if the VM is active,
including during native callbacks. The terminal REPL collects after each
completed or failed submission. An embedding host chooses its own schedule.

The managed heap has a 64 MiB limit per VM.
The evaluator frees parsed forms after evaluation once all closures using
them have been reclaimed. `pscm_vm_memory` reports managed heap bytes
(including allocator headers) and the number of live top-level source forms.
Parser and host allocations are outside the heap byte count.

[Public interface](../src/embed/eval.h) and [C host and callback example](../tests/embed/test_eval.c)

Build with `ninja pscm-eval pscm-repl`. Run a file with
`build/bin/pscm-eval.exe script.scm`. Start an interactive session with
`build/bin/pscm-repl.exe`, or preload definitions with
`build/bin/pscm-eval.exe --repl script.scm`. The REPL prints expression
results and continues after errors. Batch mode prints only explicit output.

## Embedding compiled Scheme

## Quick Start

### 1. Compile Scheme to C

```bash
./build/bin/pscm.exe myprogram.scm -o myprogram.c
```

### 2. Compile and Link

```bash
clang myprogram.c src/runtime/types.c src/runtime/prims.c -Isrc -o myprogram
```

Or using the pre-built object files:

```bash
clang myprogram.c build/obj/runtime/types.o build/obj/runtime/prims.o -Isrc -o myprogram
```

## Generated Code Structure

The compiler generates a C file with this structure:

```c
#include "runtime/types.h"
#include "runtime/prims.h"
#include <stdio.h>

// Global variables for top-level definitions
static scm_val _g_myvar;

// Lambda/closure definitions
static scm_val _lambda_0(scm_val _closure, scm_val _k, scm_val _arg0) {
    // ... closure body ...
}

// Main entry point
static void _run_main(void) {
    // Top-level expressions executed here
}

int main(void) {
    scm_init();
    _run_main();
    scm_shutdown();
    return 0;
}
```

## Value Representation

All Scheme values are represented as `scm_val`, a 64-bit tagged value:

```c
typedef uint64_t scm_val;
```

### Immediate Values

```c
SCM_NIL          // Empty list ()
SCM_FALSE        // #f
SCM_TRUE         // #t
SCM_VOID         // Void/undefined
SCM_EOF          // End-of-file object
```

### Fixnums (Small Integers)

Integers within range are stored directly:

```c
scm_val n = scm_from_fixnum(42);
int64_t x = scm_to_fixnum(n);
int is_num = scm_is_fixnum(n);
```

Range: -2^62 to 2^62-1 (approximately +/- 4.6 * 10^18)

### Type Checking

```c
scm_is_nil(v)        // Is empty list?
scm_is_false(v)      // Is #f?
scm_is_true(v)       // Is #t?
scm_is_boolean(v)    // Is #t or #f?
scm_is_truthy(v)     // Is truthy? (anything except #f)
scm_is_fixnum(v)     // Is a small integer?
scm_is_pair(v)       // Is a pair/cons cell?
scm_is_string(v)     // Is a string?
scm_is_symbol(v)     // Is a symbol?
scm_is_vector(v)     // Is a vector?
scm_is_closure(v)    // Is a procedure?
scm_is_port(v)       // Is a port?
scm_is_char(v)       // Is a character?
scm_is_number(v)     // Is any numeric type?
scm_is_flonum(v)     // Is a floating-point number?
scm_is_rational(v)   // Is an exact rational?
scm_is_complex(v)    // Is a complex number?
```

## Runtime Initialization

Before using any Scheme values or functions:

```c
void scm_init(void);      // Initialize runtime (required)
void scm_shutdown(void);  // Clean up (optional but recommended)
```

## Creating Values

### Pairs and Lists

```c
scm_val pair = scm_cons(car, cdr);
scm_val car_val = scm_car(pair);
scm_val cdr_val = scm_cdr(pair);
scm_set_car(pair, new_car);
scm_set_cdr(pair, new_cdr);

// Create a list from variadic arguments
scm_val lst = scm_list_n(3, val1, val2, val3);
```

### Strings

```c
scm_val s = scm_make_string("hello", 5);

// Access string data
scm_string_t *str = (scm_string_t *)scm_to_ptr(s);
printf("Length: %zu, Data: %s\n", str->length, str->data);
```

### Symbols (Interned Strings)

```c
scm_val sym = scm_intern("my-symbol", 9);
scm_val sym2 = scm_make_symbol("another", 7);
```

### Numbers

```c
// Fixnums
scm_val n = scm_from_fixnum(42);

// Floating-point
scm_val f = scm_make_flonum(3.14159);

// Rationals (exact fractions)
scm_val r = scm_make_rational(1, 3);  // 1/3

// Complex
scm_val c = scm_make_complex(scm_from_fixnum(1), scm_from_fixnum(2));  // 1+2i
```

### Characters

```c
scm_val ch = scm_make_char('A');
scm_val unicode_ch = scm_make_char(0x03B1);  // Greek alpha
```

### Vectors

```c
scm_val vec = scm_make_vector(10, SCM_FALSE);  // 10 elements, filled with #f

// Access elements
scm_val elem = scm_vector_ref(vec, scm_from_fixnum(0));
scm_vector_set(vec, scm_from_fixnum(0), scm_from_fixnum(42));
```

### Bytevectors

```c
scm_val bv = scm_make_bytevector(100, 0);  // 100 bytes, all zeros
```

## Calling Scheme Procedures from C

Scheme procedures are represented as closures. To call a procedure:

```c
// Simple call (handles trampolining automatically)
scm_val result = scm_call(procedure, argc, arg1, arg2, ...);
```

Example:

```c
// Assuming 'add' is a Scheme procedure (lambda (a b) (+ a b))
extern scm_val _g_add;  // From generated code

scm_val sum = scm_call(_g_add, 2, scm_from_fixnum(10), scm_from_fixnum(20));
printf("Sum: %lld\n", (long long)scm_to_fixnum(sum));
```

## Arithmetic Operations

```c
scm_val scm_add(scm_val a, scm_val b);
scm_val scm_sub(scm_val a, scm_val b);
scm_val scm_mul(scm_val a, scm_val b);
scm_val scm_div(scm_val a, scm_val b);

// Variadic versions
scm_val scm_add_n(int argc, ...);  // (+ a b c ...)
scm_val scm_mul_n(int argc, ...);  // (* a b c ...)
```

## Comparison Operations

```c
scm_val scm_num_eq(scm_val a, scm_val b);  // =
scm_val scm_num_lt(scm_val a, scm_val b);  // <
scm_val scm_num_gt(scm_val a, scm_val b);  // >
scm_val scm_num_le(scm_val a, scm_val b);  // <=
scm_val scm_num_ge(scm_val a, scm_val b);  // >=

scm_val scm_eq(scm_val a, scm_val b);      // eq?
scm_val scm_eqv(scm_val a, scm_val b);     // eqv?
scm_val scm_equal(scm_val a, scm_val b);   // equal?
```

## I/O Operations

### Standard Ports

```c
extern scm_val scm_stdin_port;
extern scm_val scm_stdout_port;
extern scm_val scm_stderr_port;

scm_val scm_current_input_port(void);
scm_val scm_current_output_port(void);
scm_val scm_current_error_port(void);
```

### File I/O

```c
scm_val port = scm_open_input_file(scm_make_string("input.txt", 9));
scm_val out = scm_open_output_file(scm_make_string("output.txt", 10));

scm_close_port(port);
```

### Character I/O

```c
scm_val ch = scm_read_char(0);           // Read from current input
scm_val ch = scm_read_char(1, port);     // Read from specific port
scm_val ch = scm_peek_char(0);           // Peek at next character
scm_write_char(1, ch);                   // Write to current output
scm_write_char(2, ch, port);             // Write to specific port
```

### Output

```c
scm_display(value);        // Display value (no quotes on strings)
scm_write(value);          // Write value (with quotes on strings)
scm_newline();             // Print newline
scm_print(value);          // Internal: print value for debugging
```

## Error Handling

```c
// Raise an error (does not return)
scm_error("error message", irritant_value);

// Create error object
scm_val err = scm_error_object(2, scm_make_string("error!", 6), val);

// Check error objects
if (scm_error_objectp(v) == SCM_TRUE) {
    scm_val msg = scm_error_message(v);
    scm_val irritants = scm_error_irritants(v);
}
```

## Exception Handling

```c
// Push/pop exception handlers
scm_push_exception_handler(handler_closure);
scm_pop_exception_handler();

// Raise exceptions
scm_raise(exception_value);          // Non-continuable
scm_raise_continuable(exception);    // Continuable

// With exception handler
scm_val result = scm_with_exception_handler(handler, thunk);
```

## Advanced: CPS and Trampolining

The runtime uses Continuation-Passing Style (CPS) with trampolining for proper tail-call optimization. This is mostly transparent when using `scm_call`, but can be used directly:

```c
// Create a thunk (pending call)
scm_val thunk = scm_bounce(closure, arg);
scm_val thunk = scm_bounce2(closure, arg1, arg2);

// Run trampoline
scm_val result = scm_trampoline(thunk);
```

## Complete Embedding Example

```c
#include "runtime/types.h"
#include "runtime/prims.h"
#include <stdio.h>

// Include your compiled Scheme code
// (or declare extern for the globals you need)

int main(int argc, char **argv) {
    // Initialize the Scheme runtime
    scm_init();

    // Create some Scheme values
    scm_val a = scm_from_fixnum(10);
    scm_val b = scm_from_fixnum(20);

    // Perform arithmetic
    scm_val sum = scm_add(a, b);
    printf("10 + 20 = %lld\n", (long long)scm_to_fixnum(sum));

    // Create a list
    scm_val lst = scm_list_n(3,
        scm_from_fixnum(1),
        scm_from_fixnum(2),
        scm_from_fixnum(3));

    // Print the list
    printf("List: ");
    scm_display(lst);
    scm_newline();

    // Get list length
    scm_val len = scm_length(lst);
    printf("Length: %lld\n", (long long)scm_to_fixnum(len));

    // Clean up
    scm_shutdown();
    return 0;
}
```

Compile with:

```bash
clang myapp.c src/runtime/types.c src/runtime/prims.c -Isrc -o myapp
```

## Memory management for compiled programs

Standalone generated C programs have two allocator options.

### Without Garbage Collection (Default)

By default, the runtime uses simple malloc-based allocation. Memory is allocated but never explicitly freed. This is suitable for short-running programs or scripts.

```bash
# Compile without GC
clang myprogram.c src/runtime/types.c src/runtime/prims.c -Isrc -o myprogram
```

### With Boehm Garbage Collector

For long-running programs or programs that allocate significant amounts of memory, enable Boehm GC:

```bash
# Install Boehm GC (Ubuntu/Debian)
sudo apt-get install libgc-dev

# Install Boehm GC (macOS with Homebrew)
brew install bdw-gc

# Install Boehm GC (Windows with MSYS2)
pacman -S mingw-w64-x86_64-gc

# Compile with GC support
clang -DPSCM_USE_BOEHM_GC myprogram.c src/runtime/types.c src/runtime/prims.c -Isrc -lgc -o myprogram
```

When GC is enabled:
- All Scheme allocations use `GC_MALLOC` (automatically zeroed)
- `scm_init()` calls `GC_INIT()` to initialize the collector
- `scm_shutdown()` runs a final `GC_gcollect()` to clean up
- No manual memory management is needed

The GC-enabled runtime is recommended for:
- Programs with long execution times
- Programs that create many temporary objects
- Interactive or server applications

## Thread Safety

The current implementation is not thread-safe. Do not call Scheme runtime functions from multiple threads simultaneously.

## Hash tables

Plague Scheme supports a subset of SRFI 125 through `(scheme hash-table)` and two SRFI 128 procedures through `(scheme comparator)`. A string-keyed table can store any Scheme value, including lists and `#f`.

```scheme
(import (scheme base) (scheme comparator) (scheme hash-table))

(define strings
  (make-comparator (lambda (key) (string? key))
                   (lambda (a b) (string=? a b))
                   #f
                   (lambda (key) (string-hash key))))
(define settings (make-hash-table strings))
(hash-table-set! settings "size" (list 640 480) "enabled" #f)
(hash-table-ref/default settings "size" '())  ; => (640 480)
(hash-table-contains? settings "enabled")   ; => #t
(hash-table-delete! settings "enabled")     ; => 1
```

The constructor accepts one hashable comparator. Use `hash-table?` to recognize tables. `hash-table-set!` accepts alternating keys and values, and `hash-table-delete!` accepts multiple keys and returns the number removed. The compiler accepts plain built-in library imports. Comparator callbacks should be pure, and keys must keep the same equality and hash behavior while stored.

## Supported R7RS Features

Plague Scheme implements a substantial subset of R7RS-small:

- **Core forms**: lambda, if, define, set!, quote, quasiquote
- **Derived forms**: let, let*, letrec, cond, case, and, or, when, unless, do, begin
- **Macros**: define-syntax, syntax-rules (hygienic)
- **Continuations**: call/cc, call-with-values, values, dynamic-wind
- **Numbers**: Fixnums, flonums, rationals, complex
- **Data types**: Pairs, vectors, strings, symbols, bytevectors, characters
- **I/O**: Ports, file I/O, string ports
- **Exceptions**: raise, guard, with-exception-handler

## Compiler Options

```
Usage: pscm [options] <input.scm>
Options:
  -o <file>    Output file (default: stdout)
  -L <dir>     Add library search path
  -t           Tokenize only (debug)
  -p           Parse only (debug)
  -h           Show help
```

## Library System

R7RS-style libraries are supported via `define-library`:

```scheme
(define-library (mylib utils)
  (export square double)
  (import (scheme base))
  (begin
    (define (square x) (* x x))
    (define (double x) (* x 2))))
```

Library files use the `.sld` extension and are searched in:
1. Paths specified with `-L`
2. Current directory
3. `lib/` subdirectory
