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

### Streams, conditions and return values

Use `pscm_vm_create_with_ports(input, output, diagnostics, &error)` to
set the three textual ports for a VM. A null stream selects the corresponding
C standard stream. Keep each supplied `FILE *` open through VM destruction.
Closing a borrowed port in Scheme closes its Scheme wrapper. The host still
owns the stream. `pscm_vm_create(output, &error)` remains the output-only
shorthand.

For example, `(display (read-line) (current-error-port))` reads from that
VM's input and writes to its error stream. Ordinary output goes to its
current output port. Unhandled evaluator failures return to C, where the
host decides how to present them. Character input and output on textual ports
decode and encode UTF-8. Import `(scheme read)` to read one datum from
the current or an explicit port. The same port can then supply the next
character to `peek-char` or `read-char`. A single read accepts up to 64 KiB
including leading comments and whitespace. String ports support the same
operations. `write` prints cycles using datum labels, and `write-shared`
also labels repeated pairs and vectors.

An unhandled `raise`, `raise-continuable`, or `error` returns `PSCM_ERROR`
with `error.has_condition` set. `error.condition` holds the original Scheme
object, which can itself be `#f`. For `(error "bad input" x)`, use
`scm_error_objectp`, `scm_error_message`, and `scm_error_irritants` from
`runtime/prims.h` to inspect the message and list of irritants. Parser
diagnostics, execution limits, and native `pscm_fail` calls report a
message with `has_condition` clear. Scheme can handle explicit raises
using `with-exception-handler`. A continuable handler can return values
to the point where the condition was raised.

On success, `pscm_eval` and `pscm_call` deliver a single `scm_val` result.
Use `scm_values_count(result)` and `scm_values_ref(result, i, &item)` to
read its values in order. An ordinary result counts as one, and `(values)`
counts as zero. An out-of-range index returns false. Inside a native
callback, `scm_make_values_array(count, items)` returns up to
`SCM_VALUES_MAX` values (currently 16) to Scheme. A Scheme consumer
receives them as arguments through `call-with-values`. The REPL prints
each printable result on its own line.

Retain a condition or result with `pscm_retain` before collecting its VM
if C will use it afterward. Retaining a multiple-value result keeps its
elements alive. [C host test](../tests/embed/test_boundary.c)

### Host bindings and lifetime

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

### Continuations and tail calls

The evaluator keeps pending Scheme calls in VM memory. Tail calls, including calls through `apply`, reuse the caller's continuation. A continuation captured with `call/cc` can be retained with `pscm_retain` and invoked repeatedly with `pscm_call` on the same VM. Its arguments become the values delivered to the saved computation. Resuming a continuation also runs any remaining forms from the original submission. Use `call-with-values` when the saved computation expects zero or several values.

On a transfer, `dynamic-wind` runs the exit thunks from the inside out and the entry thunks from the outside in. Resumption restores the saved parameter values and exception handlers. Scheme entered through a nested C callback has its own continuation boundary. An attempt to transfer across that boundary returns a diagnostic. Nested library initialization and includes evaluated through a nested C invocation also have their own boundary. Leading includes in a procedure or binding body are spliced into that body. A continuation can resume a body initializer after the host collects the VM. [Host control tests](../tests/embed/test_control.c).

### Execution limits and collection

Set an evaluator step limit with `pscm_vm_set_budget`. The default is
10,000 steps per outermost call, shared with nested Scheme calls from C.
Use `pscm_vm_set_interrupt` to poll a host cancellation flag between
evaluator steps. A nonzero poll result or an exhausted budget returns a
Scheme error. Native procedures run until they return or raise an error.

Call `pscm_vm_collect(vm)` between submissions or event deliveries to reclaim
unreachable objects. Retain each Scheme value that C needs across collection,
including values stored in a native context. A raw `scm_val` in host memory
does not keep the object alive. Collection returns zero if the VM is active,
including during native callbacks.

By default the host chooses when to collect. To reclaim temporary objects during
a single long Scheme evaluation, call `pscm_vm_set_gc_interval(vm, bytes)`
while the VM is idle. A positive interval triggers collection between outer
evaluator steps when the managed heap has grown by that many bytes since the
last collection. Zero restores manual scheduling. Retain borrowed heap values,
including results and raised conditions, before the next evaluation or procedure
call if the host will need them again. The procedure and arguments supplied to
`pscm_call` stay live until it returns.

Automatic collection pauses while native code and its nested Scheme calls run.
A single primitive or nested call can still reach the heap limit before the
next collection. The file runner and REPL use a 1 MiB interval. The REPL also
collects after each completed or failed submission.

The managed heap has a 64 MiB limit per VM.
The evaluator frees parsed forms after evaluation when closures and saved continuations have released
their references. `pscm_vm_memory` reports managed heap bytes
(including allocator headers) and the number of live top-level source forms.
Parser and host allocations are outside the heap byte count.

[Public interface](../src/embed/eval.h) and [C host and callback example](../tests/embed/test_eval.c)

Build with `ninja pscm-eval pscm-repl`. Run a file with
`build/bin/pscm-eval.exe script.scm`. Start an interactive session with
`build/bin/pscm-repl.exe`, or preload definitions with
`build/bin/pscm-eval.exe --repl script.scm`. The REPL prints expression
results and continues after errors. Batch mode prints only explicit output.
For a long computation, set the step budget before the filename, for example
`build/bin/pscm-eval.exe --steps 30000000 script.scm`.

### Command line, environment and exit

A fresh VM sees `("plague-scheme")` as its command line and an empty environment.
Use `pscm_vm_set_process_context(vm, argv, envp, &error)` to replace both.
Pass null-terminated arrays with a program name in `argv[0]` and
`NAME=VALUE` strings in `envp`. The VM copies them. A failed configuration
keeps the previous context. Environment names use exact, case-sensitive
matching. The runner supplies its environment, the script path, and any
arguments following the path. Scripts can read them with `command-line`,
`get-environment-variable`, and `get-environment-variables` from
`(scheme process-context)`.

When Scheme calls `exit` or `emergency-exit`, `pscm_eval` returns `PSCM_EXIT`
or `PSCM_EMERGENCY_EXIT`. The boolean APIs `pscm_call` and `pscm_with_vm`
return zero and put the same status in `error.status`. The host receives
the original Scheme argument in `error.exit_value`, or `#t` when omitted.
Retain a heap value before collecting the VM if you need it later. Rebuild
C and C++ hosts against the updated `pscm_error` structure.

Ordinary exit runs active evaluator `dynamic-wind` after procedures from
innermost to outermost. Emergency exit skips them. An exit during native
re-entry returns control to the C callback for cleanup and propagates when
the callback returns. After the outermost call returns, the host may destroy
the VM or start a fresh evaluation in its existing environment. Continuation
capture and re-entry through wind frames remain roadmap work. [Host test](../tests/embed/test_exit.c)

The CLI returns status 0 for an omitted argument or `#t`, passes exact integers
from 0 through 255 through as exit codes, and returns 1 for other arguments.
An exit during script preload ends the CLI before the first REPL prompt.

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

A host can submit a library declaration in one call to `pscm_eval` and
import its exports in a later call on the same VM.

```scheme
(define-library (example counter)
  (export tick! current)
  (import (scheme base))
  (begin
    (define n 0)
    (define (current) n)
    (define-syntax tick!
      (syntax-rules ()
        ((_ amount) (set! n (+ n amount)))))))

(import (rename (example counter) (tick! advance!)))
(advance! 3)
(current)  ; => 3
```

The evaluator initializes each library on first import. Multiple imports
share its bindings. Import sets support nested `only`, `except`, `prefix`,
and `rename`. A library body sees its own definitions and selected imports.
The interactive global environment starts with the existing built-ins.

Install `pscm_vm_set_library_resolver` to load a missing library from a host
resource. The callback receives the importing filename and the requested
library name as a Scheme list. It returns a filename and the text of one
`define-library` declaration. Its name must match the request. The VM also
uses this callback for library availability checks in `cond-expand`, which
can occur before initialization. Install `pscm_vm_set_include_resolver` for
`include`, `include-ci` and `include-library-declarations`. It receives the
importing filename and requested path. Both callbacks return zero for a
missing resource. Returned strings must remain valid until the next resolver
call. The VM copies the information it retains. [Public API](../src/embed/eval.h) and [in-memory resolver example](../tests/embed/test_library.c).

The file runner resolves `(example counter)` as `example/counter.sld`
relative to the importing file. Nested includes resolve relative to the
file containing the include. A host-created VM accesses library and include
files through its installed resolvers. `include-ci` and `#!fold-case` use Unicode identifier folding.

The Scheme-to-C compiler accepts plain built-in imports. Both engines use
`syntax-rules` for list and vector patterns, nested repetitions and custom
ellipsis identifiers. The roadmap tracks compiler library loading and
remaining binding and reader differences. [Conformance roadmap](R7RS-ROADMAP.md)

## Evaluation environments and host services

Use `pscm_eval` for a script or REPL that shares definitions across submissions. Use `pscm_eval_program` for a program with explicit imports. Its definitions and imported names live in a fresh scope. An import-free script uses the interaction environment. The file runner follows these rules and loads a `--repl` startup script into the interactive session.

The evaluator provides all 16 Appendix A libraries. `environment` constructs an immutable environment from the specified import sets. The interaction environment is mutable and belongs to the VM. For example, the following program imports just one procedure into the environment used by `eval`.

```scheme
(import (scheme base) (scheme eval))
(define arithmetic (environment '(rename (only (scheme base) +) (+ add))))
(eval '(add 19 23) arithmetic) ; => 42
```

Scheme can construct code by sharing list tails. For example, with `args` bound to `(list 2 3)`, evaluating `(list 'list (cons '+ args) (cons '* args))` in a base environment returns `(5 6)`. Shared subexpressions execute at each occurrence. Quoted data can contain shared and cyclic pairs and vectors. A host can retain a procedure returned by `eval` and call it after VM collection.

In a persistent session, `define-values` publishes its bindings together after the producer returns. If the value count is wrong or a destination rejects redefinition, existing bindings keep their values and new names stay unbound. Side effects performed by the producer persist. [Host regression tests](../tests/embed/test_eval_datums.c)

`load` accepts a path and an optional environment. Its default is the VM's interaction environment. An installed include resolver supplies source and a diagnostic filename relative to the calling file. Without one, the VM opens the path through its configured file service. A continuation captured by loaded Scheme code can resume that file and the calling Scheme computation after control has returned to the host.

Install a copied `scm_host_services_t` with `pscm_vm_set_host_services` between evaluations. The host retains its context pointer for the lifetime of those callbacks. Supply `open`, `exists`, and `remove` together for a custom filesystem. A successful open transfers ownership of the stream to the VM. Explicit close, idle collection and VM teardown release owned streams. The three streams passed to the VM constructor remain borrowed. Scheme can dynamically bind its current ports with `parameterize`, including across continuation exits and re-entry.

A host may supply TAI seconds and a jiffy clock independently. A custom jiffy clock needs a positive exact frequency. By default the evaluator reports monotonic milliseconds and approximates TAI as the system's Unix time plus 37 seconds. A null services pointer restores the platform defaults. Scheme handlers and the C error boundary can distinguish file and read conditions via `file-error?` and `read-error?`. [Public API](../src/embed/eval.h) and [host service fixture](../tests/embed/test_services.c).
