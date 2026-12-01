; Test file for R7RS library system

; Define a simple library
(define-library (mylib utils)
  (export square double)
  (import (scheme base))
  (begin
    (define (square x) (* x x))
    (define (double x) (* x 2))))

; For now, just test that it parses correctly
; A full test would require import support in the main program
(define result 42)
result
