(define-library (mylib utils)
  (export square double helper)
  (import (scheme base))
  (begin
    (define (helper x) (+ x 1))
    (define (square x) (* x x))
    (define (double x) (* x 2))))
