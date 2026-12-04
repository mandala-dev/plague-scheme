(import (scheme base) (scheme char) (scheme inexact) (scheme read)
        (scheme eval) (scheme repl) (scheme file))

(define-syntax check
  (syntax-rules () ((_ expr) (if (not expr) (error "compiled check failed" 'expr)))))
(define-syntax diagnosed
  (syntax-rules () ((_ expr) (guard (condition (else (error-object? condition))) expr #f))))

;; Error recovery and atomic definitions through the compiled eval boundary.
(define interaction (interaction-environment))
(eval '(define held 7) interaction)
(check (diagnosed (eval '(define-values (held extra) (values 1)) interaction)))
(check (= (eval 'held interaction) 7))
(check (diagnosed (eval 'extra interaction)))
(eval '(define held 9) interaction)
(check (= (eval 'held interaction) 9))
(check (diagnosed (eval '(define-syntax bad (syntax-rules () (x #t))) interaction)))
(check (diagnosed (boolean=? #t #f 0)))
(check (diagnosed (symbol=? 'a 'b 0)))
(check (diagnosed (list-ref '(a b) 2)))

;; Collection while a later global and a recursive local await initialization.
(define after-collection
  (letrec ((answer (let loop ((i 512))
                     (if (zero? i) 42 (begin (make-string 4096) (loop (- i 1)))))))
    answer))
(check (= after-collection 42))

;; The exact arithmetic profile includes rationals beyond binary64 precision.
(define huge (expt 2 1000))
(check (< (- huge 1) (inexact huge) (+ huge 1)))
(check (> 9007199254740993 9007199254740992.0))
(check (= (floor-remainder 9007199254740993 2.0) 1.0))
(check (diagnosed (expt 2 2048)))
(check (not (string->number "4611686018427387905/993")))
(check (= (/ -1 (expt 2 1074)) (exact (inexact (/ -1 (expt 2 1074))))))
(check (cond-expand (exact-closed #f) (else (exact? (* huge 2)))))
(check (cond-expand (full-unicode (= (char->integer (integer->char #x10ffff)) #x10ffff)) (else #f)))
(check (cond-expand (ieee-float (and (infinite? +inf.0) (nan? +nan.0))) (else #f)))
(check (cond-expand (exact-complex (exact? #e1.2+3.4i)) (else #f)))

;; Each read starts a new label scope, including a read after an earlier error.
(define labelled (open-input-string "#1=(a . #1#) #1#"))
(define read-one read)
(define pair (read-one labelled))
(check (eq? pair (cdr pair)))
(check (guard (e (else (read-error? e))) (read labelled) #f))
(check (guard (e (else (read-error? e))) (read (open-input-string "#1=#1#")) #f))
(check (guard (e (else (read-error? e))) (read (open-input-string "(")) #f))

(check (eq? (call/cc (lambda (escape)
                     (member 'a '(b a) (lambda (key x) (escape x))))) 'b))
(check (eq? (call/cc (lambda (escape)
                     (assoc 'a '((b . 1) (a . 2)) (lambda (key x) (escape x))))) 'b))

;; Transfer twice into an extent retained by a captured continuation.
(define visits '())
(define saved #f)
(define n 0)
(define p (make-parameter 1 (lambda (x) (+ x 1))))
(define (mark x) (set! visits (cons x visits)))
(dynamic-wind
 (lambda () (mark (p)))
 (lambda ()
   (parameterize ((p 7))
     (call/cc (lambda (k) (set! saved k))) (mark (p))))
 (lambda () (mark (p))))
(set! n (+ n 1))
(if (< n 3) (saved))
(check (equal? (reverse visits) '(2 8 2 2 8 2 2 8 2)))
(check (= (p) 2))
(check (equal? (call-with-values
                 (lambda () (call/cc (lambda (k) (k 4 5 6))))
                 list)
               '(4 5 6)))
(check (diagnosed (with-exception-handler (lambda (e) 'returned) (lambda () (raise 'bad)))))

(write-string "PASS compiled semantics")
(newline)
