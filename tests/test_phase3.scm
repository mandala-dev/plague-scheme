; Comprehensive Phase 3 CPS/Trampolining Test

; Test 1: Deep tail recursion (1 million iterations)
(define (count-down n)
  (if (= n 0)
      #t
      (count-down (- n 1))))

; Test 2: Mutual tail recursion
(define (even? n)
  (if (= n 0)
      #t
      (odd? (- n 1))))

(define (odd? n)
  (if (= n 0)
      #f
      (even? (- n 1))))

; Test 3: call/cc early exit
(define (test-escape)
  (call/cc (lambda (k)
             (k 42)
             100)))

; Test 4: call/cc in non-tail position
(define (test-add-escape)
  (+ 10 (call/cc (lambda (k)
                   (k 7)
                   5))))

; Test 5: values and call-with-values
(define (test-values)
  (call-with-values
    (lambda () (values 10 20 30))
    (lambda (a b c) (+ a (+ b c)))))

; Run all tests
(define passed 0)
(define failed 0)

; Deep recursion test (use 100000 for quick test)
(if (count-down 100000)
    42  ; placeholder for now - just checking it doesn't crash
    0)
