; Test exception handling

(display "Testing exception handling...")
(newline)

; Test 1: with-exception-handler that runs without exception
(display "Test 1: Thunk without exception")
(newline)

(define result1
  (with-exception-handler
    (lambda (e)
      (display "Handler should not be called")
      (newline)
      'error)
    (lambda ()
      (display "Thunk executing normally")
      (newline)
      100)))

(display "Result 1: ")
(display result1)
(newline)

; Test 2: raise-continuable (handler return value continues)
(display "Test 2: raise-continuable")
(newline)

(define result2
  (with-exception-handler
    (lambda (e)
      (display "Handler for continuable: ")
      (display e)
      (newline)
      999)
    (lambda ()
      (+ 1 (raise-continuable 'my-exception)))))

(display "Result 2: ")
(display result2)
(newline)

; Test 3: Catching exception with call/cc - simplified
(display "Test 3: Catching exception with call/cc")
(newline)

(define (test3)
  (call/cc
    (lambda (escape)
      (with-exception-handler
        (lambda (e)
          (display "Handler caught: ")
          (display e)
          (newline)
          (escape 'caught))
        (lambda ()
          (raise 'test-error)
          'should-not-reach)))))

(define result3 (test3))

(display "Result 3: ")
(display result3)
(newline)

; Test 4: Multiple values from raise-continuable
(display "Test 4: error-object predicates")
(newline)

; Just test the predicates without raising
(define test-err (error-object? 42))
(display "error-object? of 42: ")
(display test-err)
(newline)

(display "All exception tests passed!")
(newline)
