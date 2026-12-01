; Comprehensive R7RS-small Standard Library Test

(display "=== R7RS-small Standard Library Tests ===")
(newline)
(newline)

; Track test results
(define tests-passed 0)
(define tests-failed 0)

(define (test name expected actual)
  (display name)
  (display ": ")
  (if (equal? expected actual)
      (begin
        (display "PASS")
        ; Can't modify tests-passed here without set!
        )
      (begin
        (display "FAIL - expected ")
        (display expected)
        (display " got ")
        (display actual)))
  (newline))

; =====================
; Section 1: Numbers
; =====================
(display "--- Section 1: Numbers ---")
(newline)

(test "integer?" #t (integer? 42))
(test "integer? flonum" #f (integer? 3.14))
(test "real?" #t (real? 3.14))
(test "number?" #t (number? 42))
(test "zero?" #t (zero? 0))
(test "positive?" #t (positive? 5))
(test "negative?" #t (negative? -5))
(test "odd?" #t (odd? 7))
(test "even?" #t (even? 8))
(test "abs negative" 5 (abs -5))
(test "abs positive" 3 (abs 3))
(test "max" 10 (max 3 10 7))
(test "min" 3 (min 3 10 7))
(test "gcd" 6 (gcd 18 24))
(test "lcm" 12 (lcm 4 6))
(test "quotient" 3 (quotient 10 3))
(test "remainder" 1 (remainder 10 3))
(test "modulo" 1 (modulo 10 3))
(test "floor" 3.0 (floor 3.7))
(test "ceiling" 4.0 (ceiling 3.2))
(test "truncate" -3.0 (truncate -3.7))
(test "round" 4.0 (round 3.5))
(newline)

; =====================
; Section 2: Booleans
; =====================
(display "--- Section 2: Booleans ---")
(newline)

(test "boolean? true" #t (boolean? #t))
(test "boolean? false" #t (boolean? #f))
(test "boolean? number" #f (boolean? 42))
(test "not true" #f (not #t))
(test "not false" #t (not #f))
(test "not 0" #f (not 0))  ; 0 is truthy in Scheme
(newline)

; =====================
; Section 3: Pairs and Lists
; =====================
(display "--- Section 3: Pairs and Lists ---")
(newline)

(test "pair?" #t (pair? '(a . b)))
(test "pair? list" #t (pair? '(1 2 3)))
(test "pair? empty" #f (pair? '()))
(test "null?" #t (null? '()))
(test "null? list" #f (null? '(1)))
(test "list?" #t (list? '(1 2 3)))
(test "list? pair" #f (list? '(a . b)))
(test "car" 1 (car '(1 2 3)))
(test "cdr" '(2 3) (cdr '(1 2 3)))
(test "cons" '(1 . 2) (cons 1 2))
(test "cons list" '(1 2 3) (cons 1 '(2 3)))
(test "length" 4 (length '(a b c d)))
(test "append" '(1 2 3 4) (append '(1 2) '(3 4)))
(test "reverse" '(3 2 1) (reverse '(1 2 3)))
(test "list-ref" 'c (list-ref '(a b c d) 2))
(test "list-tail" '(c d) (list-tail '(a b c d) 2))
(test "memq" '(b c d) (memq 'b '(a b c d)))
(test "memq not found" #f (memq 'e '(a b c d)))
(test "assq" '(b . 2) (assq 'b '((a . 1) (b . 2) (c . 3))))
(test "assq not found" #f (assq 'd '((a . 1) (b . 2))))
(newline)

; =====================
; Section 4: Strings
; =====================
(display "--- Section 4: Strings ---")
(newline)

(test "string?" #t (string? "hello"))
(test "string? number" #f (string? 42))
(test "string-length" 5 (string-length "hello"))
(test "string-ref" #\e (string-ref "hello" 1))
(test "string=?" #t (string=? "abc" "abc"))
(test "string=? diff" #f (string=? "abc" "abd"))
(test "string<?" #t (string<? "abc" "abd"))
(test "string>?" #t (string>? "xyz" "abc"))
(test "substring" "ell" (substring "hello" 1 4))
(test "string-append" "helloworld" (string-append "hello" "world"))
(test "string-copy" "hello" (string-copy "hello"))
(newline)

; =====================
; Section 5: Characters
; =====================
(display "--- Section 5: Characters ---")
(newline)

(test "char?" #t (char? #\a))
(test "char? number" #f (char? 65))
(test "char=?" #t (char=? #\a #\a))
(test "char<?" #t (char<? #\a #\b))
(test "char>?" #t (char>? #\b #\a))
(test "char-alphabetic?" #t (char-alphabetic? #\a))
(test "char-numeric?" #t (char-numeric? #\5))
(test "char-whitespace?" #t (char-whitespace? #\space))
(test "char-upper-case?" #t (char-upper-case? #\A))
(test "char-lower-case?" #t (char-lower-case? #\a))
(test "char-upcase" #\A (char-upcase #\a))
(test "char-downcase" #\a (char-downcase #\A))
(test "char->integer" 65 (char->integer #\A))
(test "integer->char" #\A (integer->char 65))
(newline)

; =====================
; Section 6: Vectors
; =====================
(display "--- Section 6: Vectors ---")
(newline)

(test "vector?" #t (vector? '#(1 2 3)))
(test "vector? list" #f (vector? '(1 2 3)))
(test "vector-length" 4 (vector-length '#(a b c d)))
(test "vector-ref" 'c (vector-ref '#(a b c d) 2))
(test "make-vector" '#(0 0 0) (make-vector 3 0))
(test "vector->list" '(1 2 3) (vector->list '#(1 2 3)))
(test "list->vector" '#(a b c) (list->vector '(a b c)))
(newline)

; =====================
; Section 7: Bytevectors
; =====================
(display "--- Section 7: Bytevectors ---")
(newline)

(test "bytevector?" #t (bytevector? (make-bytevector 5)))
(test "bytevector? vector" #f (bytevector? '#(1 2 3)))
(test "bytevector-length" 5 (bytevector-length (make-bytevector 5)))
(test "make-bytevector fill" 255 (bytevector-u8-ref (make-bytevector 3 255) 0))
(newline)

; =====================
; Section 8: Symbols
; =====================
(display "--- Section 8: Symbols ---")
(newline)

(test "symbol?" #t (symbol? 'hello))
(test "symbol? string" #f (symbol? "hello"))
(test "symbol->string" "hello" (symbol->string 'hello))
(test "string->symbol" 'world (string->symbol "world"))
(test "eq? symbols" #t (eq? 'x 'x))
(newline)

; =====================
; Section 9: Equality
; =====================
(display "--- Section 9: Equality ---")
(newline)

(test "eq? same symbol" #t (eq? 'a 'a))
(test "eq? diff symbol" #f (eq? 'a 'b))
(test "eqv? numbers" #t (eqv? 42 42))
(test "equal? lists" #t (equal? '(1 2 3) '(1 2 3)))
(test "equal? nested" #t (equal? '(1 (2 3)) '(1 (2 3))))
(test "equal? strings" #t (equal? "abc" "abc"))
(test "equal? vectors" #t (equal? '#(1 2 3) '#(1 2 3)))
(newline)

; =====================
; Section 10: Control Features
; =====================
(display "--- Section 10: Control Features ---")
(newline)

(test "procedure?" #t (procedure? (lambda (x) x)))
(test "procedure? number" #f (procedure? 42))

; apply tests
(define (sum3 a b c) (+ a (+ b c)))
(test "apply" 6 (apply sum3 '(1 2 3)))

; map tests
(define (double x) (* x 2))
(test "map" '(2 4 6) (map double '(1 2 3)))

; for-each (side effects)
(display "for-each: ")
(for-each (lambda (x) (display x)) '(1 2 3))
(newline)
(newline)

; =====================
; Section 11: Exception Handling
; =====================
(display "--- Section 11: Exception Handling ---")
(newline)

; Basic with-exception-handler (no exception)
(define (handler1 e)
  (display "Handler1 called (should not happen)")
  (newline))

(define (thunk1)
  42)

(define exc-result1 (with-exception-handler handler1 thunk1))
(test "with-exception-handler no exc" 42 exc-result1)

; raise-continuable test
(define (handler2 e)
  (display "Continuable handler: ")
  (display e)
  (newline)
  100)  ; Return value continues computation

(define (thunk2)
  (+ 1 (raise-continuable 'my-exc)))

(define exc-result2 (with-exception-handler handler2 thunk2))
(test "raise-continuable" 101 exc-result2)

(test "error-object?" #f (error-object? 42))
(newline)

; =====================
; Section 12: Dynamic-wind
; =====================
(display "--- Section 12: Dynamic-wind ---")
(newline)

(define dw-sequence '())

(define (add-seq! item)
  ; Since we don't have set!, just display
  (display item)
  (display " "))

(display "dynamic-wind sequence: ")
(define dw-result
  (dynamic-wind
    (lambda () (display "before "))
    (lambda () (display "thunk ") 99)
    (lambda () (display "after"))))
(newline)
(test "dynamic-wind result" 99 dw-result)
(newline)

; =====================
; Section 13: Conversions
; =====================
(display "--- Section 13: Conversions ---")
(newline)

(test "number->string" "42" (number->string 42))
(test "string->number" 123 (string->number "123"))
(test "string->number invalid" #f (string->number "abc"))
(test "string->list" '(#\a #\b #\c) (string->list "abc"))
(test "list->string" "xyz" (list->string '(#\x #\y #\z)))
(newline)

; =====================
; Summary
; =====================
(display "=== All standard library tests completed! ===")
(newline)
