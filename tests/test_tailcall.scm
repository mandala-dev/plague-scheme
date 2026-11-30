; Test tail call optimization with a simple tail-recursive loop
(define (count-down n)
  (if (= n 0)
      0
      (count-down (- n 1))))

(count-down 10)
