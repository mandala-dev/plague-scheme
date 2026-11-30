; Test call/cc - non-tail position
; call/cc in an argument position (non-tail)
(define (test-add)
  (+ 10 (call/cc (lambda (k)
                   5))))

; Should return 10 + 5 = 15
(test-add)
