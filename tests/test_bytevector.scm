; Test bytevector operations

(display "=== Bytevector Operations ===") (newline)

; Create bytevector
(define bv (bytevector 1 2 3 4 5))
(display "bytevector 1 2 3 4 5: ") (display bv) (newline)

; Predicate
(display "bytevector? bv: ") (display (bytevector? bv)) (newline)
(display "bytevector? \"hello\": ") (display (bytevector? "hello")) (newline)

; Length
(display "bytevector-length: ") (display (bytevector-length bv)) (newline)

; Reference
(display "bytevector-u8-ref bv 2: ") (display (bytevector-u8-ref bv 2)) (newline)

; Set
(bytevector-u8-set! bv 2 99)
(display "after bytevector-u8-set! bv 2 99: ") (display bv) (newline)

; Make bytevector with fill
(display "make-bytevector 4 42: ") (display (make-bytevector 4 42)) (newline)
(display "make-bytevector 3: ") (display (make-bytevector 3)) (newline)

; Copy
(define bv2 (bytevector-copy bv))
(display "bytevector-copy: ") (display bv2) (newline)

; Append
(define bv3 (bytevector-append (bytevector 1 2) (bytevector 3 4) (bytevector 5)))
(display "bytevector-append: ") (display bv3) (newline)

; UTF-8 conversion
(define s "hello")
(define bv4 (string->utf8 s))
(display "string->utf8 \"hello\": ") (display bv4) (newline)
(display "utf8->string of above: ") (display (utf8->string bv4)) (newline)

(newline)
(display "=== All bytevector tests passed! ===") (newline)
42
