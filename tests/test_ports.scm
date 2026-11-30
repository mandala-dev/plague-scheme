; Test port operations

; Test port predicates
(display "Testing port predicates...")
(newline)

(display "current-input-port: ")
(display (input-port? (current-input-port)))
(newline)

(display "current-output-port: ")
(display (output-port? (current-output-port)))
(newline)

(display "port? of current-output-port: ")
(display (port? (current-output-port)))
(newline)

(display "textual-port? of stdout: ")
(display (textual-port? (current-output-port)))
(newline)

(display "input-port-open? of stdin: ")
(display (input-port-open? (current-input-port)))
(newline)

(display "output-port-open? of stdout: ")
(display (output-port-open? (current-output-port)))
(newline)

; Test eof-object
(display "eof-object?: ")
(display (eof-object? (eof-object)))
(newline)

(display "eof-object? on #f: ")
(display (eof-object? #f))
(newline)

; Test write-string
(display "write-string test: ")
(write-string "hello, world!")
(newline)

; Test write-char
(display "write-char test: ")
(write-char #\H)
(write-char #\i)
(write-char #\!)
(newline)

; Test write vs display
(display "write: ")
(write "a string")
(newline)

(display "display: ")
(display "a string")
(newline)

; Test flush-output-port
(flush-output-port)

(display "All port tests passed!")
(newline)
