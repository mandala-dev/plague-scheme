# Plague Scheme

A Scheme-to-C compiler targeting R7RS-small, designed for both standalone programs and embedding in C/C++ applications.

## Features

- **R7RS-small compliance** - Implements the small language standard
- **Compiles to portable C99** - Generated code works on any platform with a C compiler
- **Proper tail calls** - CPS transformation with trampolining ensures no stack overflow
- **First-class continuations** - Full `call/cc` support
- **Hygienic macros** - `syntax-rules` with proper hygiene
- **Numeric tower** - Fixnums, flonums, rationals, and complex numbers
- **Embeddable** - Easy integration into C/C++ applications
- **Optional GC** - Boehm garbage collector support for long-running programs

## Building

### Requirements

- C99 compiler (clang recommended)
- [Ninja](https://ninja-build.org/) build system
- Optional: [Boehm GC](https://www.hboehm.info/gc/) for garbage collection

### Build

```bash
# Build the compiler
ninja

# Build everything (compiler + REPL)
ninja pscm pscm-repl
```

## Usage

### Compiling Scheme Programs

```bash
# Compile Scheme to C
./pscm program.scm -o program.c

# Compile the generated C to executable
clang program.c src/runtime/types.c src/runtime/prims.c -Isrc -o program

# Run
./program
```

### Example Program

```scheme
; hello.scm
(define (factorial n)
  (if (= n 0)
      1
      (* n (factorial (- n 1)))))

(display "10! = ")
(display (factorial 10))
(newline)
```

```bash
./pscm hello.scm -o hello.c
clang hello.c src/runtime/types.c src/runtime/prims.c -Isrc -o hello
./hello
# Output: 10! = 3628800
```

### Compiler Options

```
Usage: pscm [options] <input.scm>
Options:
  -o <file>    Output file (default: stdout)
  -L <dir>     Add library search path
  -t           Tokenize only (debug)
  -p           Parse only (debug)
  -h           Show help
```

### Interactive REPL

```bash
./pscm-repl
```

The REPL supports macro expansion testing and expression parsing.

## Supported R7RS Features

The compiler also provides a small R7RS-large hash-table extension for string-keyed maps and other comparator-defined keys. See the [hash-table example](docs/EMBEDDING.md#hash-tables).

### Core Forms
- `lambda`, `if`, `define`, `set!`, `quote`, `quasiquote`

### Derived Forms
- `let`, `let*`, `letrec`, `letrec*`
- `cond`, `case`, `and`, `or`, `when`, `unless`
- `do`, `begin`

### Macros
- `define-syntax` with `syntax-rules`
- Hygienic macro expansion
- Ellipsis patterns (`...`)

### Continuations
- `call/cc` / `call-with-current-continuation`
- `call-with-values`, `values`
- `dynamic-wind`

### Data Types
- Pairs and lists
- Vectors
- Strings and characters
- Symbols
- Bytevectors
- Booleans

### Numeric Tower
- Fixnums (62-bit signed integers)
- Flonums (IEEE 754 doubles)
- Exact rationals
- Complex numbers

### I/O
- Ports (input/output, textual/binary)
- File I/O
- String ports

### Exceptions
- `raise`, `raise-continuable`
- `guard`, `with-exception-handler`
- Error objects

### Libraries
- `define-library` support
- `export`, `import`, `begin` clauses
- Standard library recognition (`(scheme base)`, etc.)

## Project Structure

```
plague-scheme/
├── src/
│   ├── compiler/       # Compiler implementation
│   │   ├── lexer.c     # Tokenizer
│   │   ├── parser.c    # S-expression parser
│   │   ├── macros.c    # Macro expander
│   │   ├── codegen.c   # C code generator
│   │   ├── library.c   # Library system
│   │   └── main.c      # Compiler entry point
│   ├── runtime/        # Runtime library
│   │   ├── types.c     # Value representation, GC
│   │   └── prims.c     # Primitive operations
│   └── repl/           # Interactive REPL
│       └── repl.c
├── tests/              # Test suite
├── lib/                # Standard libraries (.sld files)
├── docs/               # Documentation
│   └── EMBEDDING.md    # C embedding guide
└── build.ninja         # Build configuration
```

## Embedding in C/C++

Plague Scheme is designed for easy embedding. See [docs/EMBEDDING.md](docs/EMBEDDING.md) for the complete API reference.

### Quick Example

```c
#include "runtime/types.h"
#include "runtime/prims.h"

int main(void) {
    scm_init();

    // Create Scheme values
    scm_val a = scm_from_fixnum(10);
    scm_val b = scm_from_fixnum(20);
    scm_val sum = scm_add(a, b);

    printf("10 + 20 = %lld\n", (long long)scm_to_fixnum(sum));

    scm_shutdown();
    return 0;
}
```

## Garbage Collection

By default, memory is allocated but not freed (suitable for scripts). For long-running programs, enable Boehm GC:

```bash
# Install Boehm GC
# Ubuntu/Debian: sudo apt-get install libgc-dev
# macOS: brew install bdw-gc
# MSYS2: pacman -S mingw-w64-x86_64-gc

# Compile with GC
clang -DPSCM_USE_BOEHM_GC program.c src/runtime/types.c src/runtime/prims.c -Isrc -lgc -o program
```

## Implementation Notes

### Compilation Pipeline

```
Scheme Source
     │
     ▼
  Lexer → Tokens
     │
     ▼
  Parser → S-expressions (AST)
     │
     ▼
  Macro Expander → Expanded AST
     │
     ▼
  Code Generator → C Code
     │
     ▼
  C Compiler → Executable
```

### CPS Transformation

All function calls use Continuation-Passing Style (CPS) with trampolining:
- Every function takes an extra continuation parameter
- Tail calls return thunks instead of making direct calls
- A trampoline loop executes thunks until a final value is reached

This guarantees proper tail recursion without stack overflow, even for millions of recursive calls.

### Value Representation

Values use a tagged pointer scheme (64-bit):
- Fixnums: Immediate (low bit = 0)
- Heap objects: Tagged pointers (low bit = 1)
- Special values: `#t`, `#f`, `()`, void, eof

## Testing

```bash
# Run a single test
./pscm tests/test1.scm -o test.c
clang test.c src/runtime/types.c src/runtime/prims.c -Isrc -o test
./test

# The test suite covers:
# - Basic arithmetic
# - Lambda and closures
# - Tail call optimization
# - call/cc and continuations
# - Macros and hygiene
# - Standard library functions
# - Exception handling
# - I/O operations
```

## License

MIT License

## Acknowledgments

- R7RS-small specification: https://small.r7rs.org/
- Boehm-Demers-Weiser GC: https://www.hboehm.info/gc/
