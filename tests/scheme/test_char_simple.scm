; Simple character test

(define (test name expected actual)
  (display name)
  (display ": ")
  (if (equal? expected actual)
      (display "PASS")
      (begin
        (display "FAIL - expected ")
        (display expected)
        (display " got ")
        (display actual)))
  (newline))

(test "char literal" #\A #\A)
(test "char-upcase" #\A (char-upcase #\a))
(test "string-ref" #\e (string-ref "hello" 1))
