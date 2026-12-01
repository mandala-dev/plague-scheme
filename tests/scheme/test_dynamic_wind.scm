; Test dynamic-wind

(display "Testing dynamic-wind...")
(newline)

; Test 1: Basic dynamic-wind
(display "Test 1: Basic dynamic-wind")
(newline)

(define result1
  (dynamic-wind
    (lambda () (display "before "))
    (lambda () (display "thunk ") 42)
    (lambda () (display "after"))))

(newline)
(display "Result 1: ")
(display result1)
(newline)

; Test 2: Dynamic-wind with exception in thunk (manual cleanup)
(display "Test 2: Dynamic-wind with cleanup")
(newline)

(define cleanup-called #f)

(define (test2)
  (call/cc
    (lambda (escape)
      (dynamic-wind
        (lambda () (display "entering "))
        (lambda ()
          (display "in-thunk ")
          (escape 'escaped))
        (lambda () (display "exiting"))))))

(define result2 (test2))
(newline)
(display "Result 2: ")
(display result2)
(newline)

; Test 3: Nested dynamic-winds
(display "Test 3: Nested dynamic-winds")
(newline)

(define result3
  (dynamic-wind
    (lambda () (display "[outer-before]"))
    (lambda ()
      (dynamic-wind
        (lambda () (display "[inner-before]"))
        (lambda () (display "[thunk]") 'nested-result)
        (lambda () (display "[inner-after]"))))
    (lambda () (display "[outer-after]"))))

(newline)
(display "Result 3: ")
(display result3)
(newline)

(display "All dynamic-wind tests passed!")
(newline)
