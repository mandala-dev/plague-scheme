; Test numeric tower

; Test rationals
(display "Rational 1/2: ") (display 1/2) (newline)
(display "Rational 3/4: ") (display 3/4) (newline)

; Test floats
(display "Float 3.14: ") (display 3.14) (newline)
(display "Float 1e10: ") (display 1e10) (newline)

; Test different radix
(display "Binary #b1010: ") (display #b1010) (newline)
(display "Octal #o17: ") (display #o17) (newline)
(display "Hex #xFF: ") (display #xFF) (newline)

; Test predicates
(display "integer? 42: ") (display (integer? 42)) (newline)
(display "real? 3.14: ") (display (real? 3.14)) (newline)
(display "rational? 1/2: ") (display (rational? 1/2)) (newline)
(display "exact? 42: ") (display (exact? 42)) (newline)
(display "inexact? 3.14: ") (display (inexact? 3.14)) (newline)

; Test numeric value predicates
(display "zero? 0: ") (display (zero? 0)) (newline)
(display "positive? 5: ") (display (positive? 5)) (newline)
(display "negative? -3: ") (display (negative? -3)) (newline)
(display "odd? 7: ") (display (odd? 7)) (newline)
(display "even? 8: ") (display (even? 8)) (newline)

; Test math functions
(display "abs -5: ") (display (abs -5)) (newline)
(display "max 3 7 2: ") (display (max 3 7 2)) (newline)
(display "min 3 7 2: ") (display (min 3 7 2)) (newline)
(display "floor 3.7: ") (display (floor 3.7)) (newline)
(display "ceiling 3.2: ") (display (ceiling 3.2)) (newline)
(display "truncate -3.7: ") (display (truncate -3.7)) (newline)
(display "round 3.5: ") (display (round 3.5)) (newline)
(display "gcd 12 18: ") (display (gcd 12 18)) (newline)
(display "lcm 4 6: ") (display (lcm 4 6)) (newline)
(display "sqrt 16: ") (display (sqrt 16)) (newline)
(display "expt 2 10: ") (display (expt 2 10)) (newline)

; Test rational operations
(display "numerator 3/4: ") (display (numerator 3/4)) (newline)
(display "denominator 3/4: ") (display (denominator 3/4)) (newline)

; Test exactness conversion
(display "exact->inexact 42: ") (display (exact->inexact 42)) (newline)

; Final result
(+ 10 5)
