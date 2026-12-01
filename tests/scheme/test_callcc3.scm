; Test call/cc - escape from non-tail position
; call/cc with escape in argument position
(define (test-escape-add)
  (+ 10 (call/cc (lambda (k)
                   (k 7)    ; escape with 7
                   5))))    ; 5 is never reached

; Should return 10 + 7 = 17 (not 15)
(test-escape-add)
