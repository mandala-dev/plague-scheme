; Test hygiene - the macro's 'x' should not capture user's 'x'
(define-syntax or
  (syntax-rules ()
    ((or) #f)
    ((or test) test)
    ((or test1 test2 ...)
     (let ((x test1))
       (if x x (or test2 ...))))))

; User defines x = 999
; (or x 1) should return 999 (the user's x), not something else
(let ((x 999))
  (or #f x))
