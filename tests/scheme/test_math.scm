; Test math functions

; Trigonometry
(display "sin(0): ") (display (sin 0)) (newline)
(display "cos(0): ") (display (cos 0)) (newline)
(display "tan(0): ") (display (tan 0)) (newline)

; Logarithms and exponentials
(display "exp(0): ") (display (exp 0)) (newline)
(display "exp(1): ") (display (exp 1)) (newline)
(display "log(1): ") (display (log 1)) (newline)

; Square root of negative (should return complex)
(display "sqrt(-1): ") (display (sqrt -1)) (newline)

; Complex operations
(display "make-rectangular 3 4: ") (display (make-rectangular 3 4)) (newline)
(display "magnitude 3+4i: ") (display (magnitude (make-rectangular 3 4))) (newline)
(display "real-part 3+4i: ") (display (real-part (make-rectangular 3 4))) (newline)
(display "imag-part 3+4i: ") (display (imag-part (make-rectangular 3 4))) (newline)

; Rational arithmetic
(display "1/2 + 1/4 = ") (display (+ 1/2 1/4)) (newline)
(display "3/4 * 2/3 = ") (display (* 3/4 2/3)) (newline)

; Final output
42
