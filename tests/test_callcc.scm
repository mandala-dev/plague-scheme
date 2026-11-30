; Test call/cc - early exit from a computation
; This test uses call/cc in tail position
(define (test-escape)
  (call/cc (lambda (k)
             (k 42)
             100)))  ; 100 is never reached

; Should return 42
(test-escape)
