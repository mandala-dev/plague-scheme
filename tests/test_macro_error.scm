; Test file with macro error
(define-syntax my-macro
  (syntax-rules ()
    ((my-macro a b) (+ a b))))

; Call with wrong number of args
(my-macro 1)
