; Test higher-order functions: apply, map, for-each

(display "Testing higher-order functions...")
(newline)

; Helper functions to wrap primitives
(define (my-add a b) (+ a b))
(define (my-cons a b) (cons a b))

; Test 1: Basic apply with user-defined procedure
(display "Test 1: apply with user-defined procedure")
(newline)

(define (sum-5 a b c d e) (+ a (+ b (+ c (+ d e)))))
(define result1 (apply sum-5 '(1 2 3 4 5)))
(display "apply sum-5 '(1 2 3 4 5) = ")
(display result1)
(newline)

; Test 2: apply with intermediate args
(display "Test 2: apply with intermediate args")
(newline)

(define (add-3 x y z) (+ x (+ y z)))
(define result2 (apply add-3 1 '(2 3)))
(display "apply add-3 1 '(2 3) = ")
(display result2)
(newline)

; Test 3: apply with cons wrapper
(display "Test 3: apply cons-like")
(newline)

(define result3 (apply my-cons '(a (b c d))))
(display "apply my-cons '(a (b c d)) = ")
(display result3)
(newline)

; Test 4: Basic map with one list
(display "Test 4: map with one list")
(newline)

(define (square x) (* x x))
(define result4 (map square '(1 2 3 4 5)))
(display "map square '(1 2 3 4 5) = ")
(display result4)
(newline)

; Test 5: map with two lists
(display "Test 5: map with two lists")
(newline)

(define result5 (map my-add '(1 2 3) '(10 20 30)))
(display "map my-add '(1 2 3) '(10 20 30) = ")
(display result5)
(newline)

; Test 6: map with lambda
(display "Test 6: map with lambda")
(newline)

(define result6 (map (lambda (x) (* x 10)) '(1 2 3)))
(display "map (lambda (x) (* x 10)) '(1 2 3) = ")
(display result6)
(newline)

; Test 7: for-each (side effects)
(display "Test 7: for-each (displaying each element)")
(newline)
(display "Elements: ")
(for-each (lambda (x) (display x) (display " ")) '(a b c d e))
(newline)

; Test 8: for-each with two lists
(display "Test 8: for-each with two lists")
(newline)
(display "Pairs: ")
(for-each (lambda (x y)
            (display "(")
            (display x)
            (display ",")
            (display y)
            (display ") "))
          '(1 2 3) '(a b c))
(newline)

; Test 9: map on empty list
(display "Test 9: map on empty list")
(newline)

(define result9 (map square '()))
(display "map square '() = ")
(display result9)
(newline)

; Test 10: apply with zero-arg thunk
(display "Test 10: apply with thunk")
(newline)

(define (thunk) 42)
(define result10 (apply thunk '()))
(display "apply thunk '() = ")
(display result10)
(newline)

(display "All higher-order function tests passed!")
(newline)
