# Plague Scheme

A Scheme-to-C compiler targeting R7RS-small, designed for both standalone programs and embedding in C/C++ applications.

## Features

- **R7RS-small target** - The embedded evaluator and Scheme-to-C compiler pass 173 portable programs, behavioral probes for all 557 Appendix A bindings and all 1,240 assertions in the unmodified Chibi R7RS-small fixture on 64-bit Windows and Linux. [Windows qualification](docs/R7RS-WINDOWS.md) · [Linux qualification](docs/R7RS-LINUX.md) · [Compatibility roadmap](docs/R7RS-ROADMAP.md)
- **Compiles to portable C99** - Generated code works on any platform with a C compiler
- **Embedded tail calls** - The evaluator runs a million mutual tail calls through its explicit evaluation loop
- **First-class continuations** - The evaluator supports repeated `call/cc` re-entry, including across host calls and collection
- **Hygienic macros** - `syntax-rules` with proper hygiene
- **Numeric tower** - Fixnums, flonums, rationals, and complex numbers. See the [data and numeric profile](docs/DATA-NUMERIC-PROFILE.md) for exact ranges, precision and supported syntax
- **Embeddable** - Easy integration into C/C++ applications
- **Optional GC** - Boehm garbage collector support for long-running programs

## Building

### Requirements

- C99 compiler (clang recommended)
- [Ninja](https://ninja-build.org/) build system
- Optional: [Boehm GC](https://www.hboehm.info/gc/) for garbage collection

### Build

```bash
# Linux build with Clang, Ninja and Python 3
cmake -S . -B build/native -G Ninja -DCMAKE_C_COMPILER=clang -DBUILD_TESTING=ON
cmake --build build/native --target pscm pscm-eval pscm-repl
```

## Usage

### Compiling Scheme Programs

```bash
# Compile Scheme to C
./build/native/pscm program.scm -o program.c

# Compile the generated C to executable
clang program.c build/native/libplague_scheme_embed.a -Isrc -lm -o program

# Run
./program
```

The static library supplies the runtime, reader and evaluator services used by generated C. A compiled program using `eval`, `environment` or `load` runs with a persistent evaluator. Compiled and evaluated procedures share continuations, runtime values and the mutable locations exported by statically imported libraries. The compiler resolves library files relative to the importing file and searches directories supplied with `-L`.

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
./build/native/pscm hello.scm -o hello.c
clang hello.c build/native/libplague_scheme_embed.a -Isrc -lm -o hello
./hello
# Output: 10! = 3628800
```

### Compiler Options

```
Usage: pscm [options] <input.scm>
Options:
  -o <file>    Output file (default: stdout)
  -L <dir>     Add library search path
  --repl       Start an evaluator REPL after compiled initialization
  -t           Tokenize only (debug)
  -p           Parse only (debug)
  -h           Show help
```

### Interactive REPL

```bash
./build/bin/pscm-repl.exe
```

The REPL evaluates input in a persistent VM. Use `ninja pscm-eval` and `./build/bin/pscm-eval.exe script.scm` to run a multi-form file. Add `--repl` before the filename to continue interactively.

To work with a compiled program, pass `--repl` to **the compiler**. The resulting executable runs its top-level forms once, then starts the evaluator prompt in the same VM. For the factorial example above:

```sh
./build/native/pscm --repl hello.scm -o hello.c
clang hello.c build/native/libplague_scheme_embed.a -Isrc -lm -o hello
./hello
# 10! = 3628800
# > (factorial 6)
# 720
```

Top-level variables and procedures defined by the program use the same mutable locations in compiled code and at the prompt. You can use `set!`, redefine a procedure, and pass an evaluated closure to a compiled function. The prompt starts with the interaction environment; use `import` there for additional library names and exported macros. Program-local compile-time macro definitions are scoped to compilation. EOF leaves the prompt, and `(exit 17)` returns process status 17.

The evaluator supports user libraries, renamed macro and procedure imports,
and includes relative to the source file. Hosts can supply both library and
include source from memory. [Embedding guide](docs/EMBEDDING.md#library-system)

### Playable embedding examples

[SDL Breakout](https://github.com/mandala-dev/plague-scheme-examples/tree/main/sdl-breakout) runs its game rules in a persistent Scheme VM. The SDL host supplies input, graphics, and audio. [Cavern](https://github.com/mandala-dev/plague-scheme-examples/tree/main/cavern) uses the same embedding API for a room-based adventure with flight, combat, equipment and checkpoints.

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

## Project structure

| Location | Contents |
| --- | --- |
| `src/compiler/`, `src/repl/` | Scheme-to-C compiler and REPL |
| `src/runtime/`, `src/embed/` | Runtime and embedded evaluator |
| `src/stdlib/`, `lib/` | Scheme prelude and library sources |
| `examples/` | Example programs |
| `tests/scheme/` | Scheme regression fixtures |
| `tests/embed/` | C host integration tests |
| `tests/conformance/` | R7RS test cases and runner |
| `docs/` | Embedding guide and compatibility roadmap |
| `build/` | Local executables, objects and test output |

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

The embedded evaluator has a per-VM tracing collector. A host can collect between evaluations with `pscm_vm_collect` or enable collection during long Scheme calls with `pscm_vm_set_gc_interval`. Retained handles keep host values alive across either kind of collection. The runner and REPL use a 1 MiB interval. [Embedding guide](docs/EMBEDDING.md)

Generated programs with Scheme procedures or evaluator services use the VM collector between outer machine steps. The runtime also supports Boehm GC for allocations outside a VM.

```bash
# Install Boehm GC
# Ubuntu/Debian: sudo apt-get install libgc-dev
# macOS: brew install bdw-gc
# MSYS2: pacman -S mingw-w64-x86_64-gc

# Compile with GC
cmake -S . -B build/gc -G Ninja -DCMAKE_C_FLAGS=-DPSCM_USE_BOEHM_GC
cmake --build build/gc --target plague_scheme_embed
clang program.c build/gc/libplague_scheme_embed.a -Isrc -lgc -lm -o program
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

Generated Scheme procedures use continuation-passing style (CPS) and a trampoline.

- Every function takes an extra continuation parameter
- Tail calls return thunks instead of making direct calls
- A trampoline loop executes thunks until a final value is reached

The embedded evaluator has its own explicit stack for pending Scheme work. Its tail-call and continuation tests run through the public C API. The compiler suite checks generated tail calls, multiple values, and continuation re-entry. [Control tests](tests/embed/test_control.c) and [roadmap](docs/R7RS-ROADMAP.md).

### Value Representation

Values use a tagged pointer scheme (64-bit):
- Fixnums: Immediate (low bit = 0)
- Heap objects: Tagged pointers (low bit = 1)
- Special values: `#t`, `#f`, `()`, void, eof

## Testing

Run the C embedding test with an out-of-source CMake build:

```bash
cmake -S . -B build/embed -G Ninja -DCMAKE_C_COMPILER=clang
cmake --build build/embed
ctest --test-dir build/embed --output-on-failure
```

Run a conformance case against the Ninja-built compiler:

```bash
python tests/conformance/run.py --compiler ./build/native/pscm --case lexical-shadow
```

```bash
# Run a single test
./build/native/pscm tests/scheme/test1.scm -o build/test.c
clang build/test.c build/native/libplague_scheme_embed.a -Isrc -lm -o build/test
./build/test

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

[MIT License](LICENSE)

Bundled Unicode data and Chibi test fixtures carry their own notices. [Unicode license](src/runtime/UNICODE-LICENSE.txt) and [Chibi license](tests/conformance/chibi/COPYING).

## Acknowledgments

- R7RS-small specification: https://small.r7rs.org/
- Boehm-Demers-Weiser GC: https://www.hboehm.info/gc/
