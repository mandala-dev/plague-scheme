(import (scheme base) (scheme comparator) (scheme hash-table) (scheme write))

(define (check condition message)
  (if condition #t (error message)))

(define strings
  (make-comparator (lambda (key) (string? key))
                   (lambda (a b) (string=? a b))
                   #f
                   (lambda (key) (string-hash key))))
(define table (make-hash-table strings))
(check (hash-table? table) "table predicate")
(check (not (hash-table? '())) "table predicate on a list")
(check (= (hash-table-ref/default table "missing" 42) 42) "missing key default")
(hash-table-set! table "false" #f "result" (list (+ 2 3) 7))
(check (hash-table-contains? table "false") "false value counted as missing")
(check (eq? (hash-table-ref/default table "false" #t) #f) "false value lost")
(check (equal? (hash-table-ref/default table "result" #f) '(5 7)) "list value lost")
(hash-table-set! table (string-append "re" "sult") 6)
(check (= (hash-table-ref/default table "result" #f) 6) "equal key failed to update")
(check (= (hash-table-delete! table "false" "missing" "false") 1) "wrong deletion count")
(check (not (hash-table-contains? table "false")) "deleted key still present")

;; Force collisions and exercise growth independently of the string hash.
(define colliding
  (make-hash-table
    (make-comparator (lambda (key) (string? key))
                     (lambda (a b) (string=? a b))
                     #f
                     (lambda (key) 0))))
(hash-table-set! colliding "a" 1 "b" 2 "c" 3 "d" 4 "e" 5 "f" 6 "g" 7 "h" 8 "i" 9)
(check (= (hash-table-delete! colliding "e") 1) "collision deletion failed")
(check (= (hash-table-ref/default colliding "a" 0) 1) "growth lost an existing key")
(check (= (hash-table-ref/default colliding "i" 0) 9) "growth lost the inserted key")
(check (= (hash-table-ref/default colliding "e" 0) 0) "collision returned a deleted key")
(display "Hash table checks passed")
(newline)
