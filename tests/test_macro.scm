; Test macro with ellipsis
(define-syntax when
  (syntax-rules ()
    ((when test expr ...)
     (if test (begin expr ...)))))

; Multiple expressions in when body
(when #t
  (+ 1 2)
  (+ 3 4)
  (* 5 6))
