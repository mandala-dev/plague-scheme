; Debug character equality
(display "Testing character equality...")
(newline)

(define c1 #\A)
(define c2 #\A)

(display "c1 = ") (display c1) (newline)
(display "c2 = ") (display c2) (newline)

(display "char=? c1 c2 = ") (display (char=? c1 c2)) (newline)
(display "eqv? c1 c2 = ") (display (eqv? c1 c2)) (newline)
(display "equal? c1 c2 = ") (display (equal? c1 c2)) (newline)
(display "eq? c1 c2 = ") (display (eq? c1 c2)) (newline)

(define c3 (char-upcase #\a))
(display "c3 = (char-upcase #\\a) = ") (display c3) (newline)
(display "equal? c3 c1 = ") (display (equal? c3 c1)) (newline)
(display "char=? c3 c1 = ") (display (char=? c3 c1)) (newline)
