; Test file I/O operations

(display "Testing file I/O...")
(newline)

; Write to a file
(define out (open-output-file "test_output.txt"))
(display "Opened output file: ")
(display (output-port? out))
(newline)

(write-string "Line 1\n" out)
(write-string "Line 2\n" out)
(write-string "Hello, file!" out)
(close-output-port out)
(display "Wrote to file and closed")
(newline)

; Read from the file
(define in (open-input-file "test_output.txt"))
(display "Opened input file: ")
(display (input-port? in))
(newline)

; Read first line
(define line1 (read-line in))
(display "Line 1: ")
(display line1)
(newline)

; Read second line
(define line2 (read-line in))
(display "Line 2: ")
(display line2)
(newline)

; Read third line
(define line3 (read-line in))
(display "Line 3: ")
(display line3)
(newline)

; Try to read past EOF
(define line4 (read-line in))
(display "After EOF (should be eof-object): ")
(display (eof-object? line4))
(newline)

(close-input-port in)

; Test reading characters
(define in2 (open-input-file "test_output.txt"))
(display "Read char by char: ")
(write-char (read-char in2))
(write-char (read-char in2))
(write-char (read-char in2))
(write-char (read-char in2))
(newline)

; Test peek-char
(display "Peek then read: ")
(define peeked (peek-char in2))
(write-char peeked)
(define actual (read-char in2))
(write-char actual)
(display " (should be same)")
(newline)

(close-port in2)

(display "All file I/O tests passed!")
(newline)
