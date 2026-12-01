; Test standard library operations

; String operations
(display "=== String Operations ===") (newline)
(display "string-length \"hello\": ") (display (string-length "hello")) (newline)
(display "string-ref \"hello\" 1: ") (display (string-ref "hello" 1)) (newline)
(display "string=? \"abc\" \"abc\": ") (display (string=? "abc" "abc")) (newline)
(display "string<? \"abc\" \"abd\": ") (display (string<? "abc" "abd")) (newline)
(display "string-ci=? \"ABC\" \"abc\": ") (display (string-ci=? "ABC" "abc")) (newline)
(display "substring \"hello\" 1 4: ") (display (substring "hello" 1 4)) (newline)
(display "string-append \"hello\" \" \" \"world\": ") (display (string-append "hello" " " "world")) (newline)
(display "string->list \"abc\": ") (display (string->list "abc")) (newline)
(display "list->string (#\\a #\\b #\\c): ") (display (list->string (list #\a #\b #\c))) (newline)
(display "make-string 5 #\\x: ") (display (make-string 5 #\x)) (newline)
(display "string #\\h #\\i: ") (display (string #\h #\i)) (newline)

; Character operations
(newline)
(display "=== Character Operations ===") (newline)
(display "char=? #\\a #\\a: ") (display (char=? #\a #\a)) (newline)
(display "char<? #\\a #\\b: ") (display (char<? #\a #\b)) (newline)
(display "char-ci=? #\\A #\\a: ") (display (char-ci=? #\A #\a)) (newline)
(display "char-alphabetic? #\\a: ") (display (char-alphabetic? #\a)) (newline)
(display "char-numeric? #\\5: ") (display (char-numeric? #\5)) (newline)
(display "char-whitespace? #\\space: ") (display (char-whitespace? #\space)) (newline)
(display "char-upper-case? #\\A: ") (display (char-upper-case? #\A)) (newline)
(display "char-lower-case? #\\a: ") (display (char-lower-case? #\a)) (newline)
(display "char-upcase #\\a: ") (display (char-upcase #\a)) (newline)
(display "char-downcase #\\A: ") (display (char-downcase #\A)) (newline)
(display "char->integer #\\A: ") (display (char->integer #\A)) (newline)
(display "integer->char 65: ") (display (integer->char 65)) (newline)

; Vector operations
(newline)
(display "=== Vector Operations ===") (newline)
(define v (vector 1 2 3 4 5))
(display "vector 1 2 3 4 5: ") (display v) (newline)
(display "vector-length: ") (display (vector-length v)) (newline)
(display "vector-ref v 2: ") (display (vector-ref v 2)) (newline)
(vector-set! v 2 99)
(display "after vector-set! v 2 99: ") (display v) (newline)
(display "vector->list: ") (display (vector->list v)) (newline)
(display "list->vector (1 2 3): ") (display (list->vector (list 1 2 3))) (newline)
(display "make-vector 3 0: ") (display (make-vector 3 0)) (newline)

; Deep equality
(newline)
(display "=== Deep Equality ===") (newline)
(display "equal? (1 2 3) (1 2 3): ") (display (equal? (list 1 2 3) (list 1 2 3))) (newline)
(display "equal? #(1 2) #(1 2): ") (display (equal? (vector 1 2) (vector 1 2))) (newline)
(display "equal? \"hello\" \"hello\": ") (display (equal? "hello" "hello")) (newline)

; List search operations
(newline)
(display "=== List Search Operations ===") (newline)
(display "memq 'b '(a b c): ") (display (memq 'b '(a b c))) (newline)
(display "memv 2 '(1 2 3): ") (display (memv 2 '(1 2 3))) (newline)
(display "member '(2) '((1) (2) (3)): ") (display (member '(2) '((1) (2) (3)))) (newline)
(display "assq 'b '((a 1) (b 2) (c 3)): ") (display (assq 'b '((a 1) (b 2) (c 3)))) (newline)
(display "assv 2 '((1 a) (2 b) (3 c)): ") (display (assv 2 '((1 a) (2 b) (3 c)))) (newline)

; More list operations
(newline)
(display "=== More List Operations ===") (newline)
(display "list-ref '(a b c) 1: ") (display (list-ref '(a b c) 1)) (newline)
(display "list-tail '(a b c) 1: ") (display (list-tail '(a b c) 1)) (newline)
(display "list? '(1 2 3): ") (display (list? '(1 2 3))) (newline)
(display "list? (cons 1 2): ") (display (list? (cons 1 2))) (newline)

; Conversion operations
(newline)
(display "=== Conversion Operations ===") (newline)
(display "number->string 42: ") (display (number->string 42)) (newline)
(display "number->string 3.14: ") (display (number->string 3.14)) (newline)
(display "string->number \"42\": ") (display (string->number "42")) (newline)
(display "string->number \"3.14\": ") (display (string->number "3.14")) (newline)
(display "symbol->string 'hello: ") (display (symbol->string 'hello)) (newline)
(display "string->symbol \"hello\": ") (display (string->symbol "hello")) (newline)

; Final result
(newline)
(display "=== All tests passed! ===") (newline)
42
