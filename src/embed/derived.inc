/* Standard derived forms evaluated in the VM builtin environment. */
#define PSCM_NATIVE_CASE
#include "compiler/derived_syntax.inc"
#undef PSCM_NATIVE_CASE
"(define (call-with-input-file path proc) (call-with-port (open-input-file path) proc))\n"
"(define (call-with-output-file path proc) (call-with-port (open-output-file path) proc))\n"
"(define (with-input-from-file path thunk)\n"
"  (call-with-input-file path (lambda (p) (parameterize ((current-input-port p)) (thunk)))))\n"
"(define (with-output-to-file path thunk)\n"
"  (call-with-output-file path (lambda (p) (parameterize ((current-output-port p)) (thunk)))))\n"
