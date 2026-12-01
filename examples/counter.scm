(define (make-counter)
  (let ((n 0))
    (lambda (delta)
      (set! n (+ n delta))
      n)))

(define count (make-counter))
(display (count 3))
(newline)
