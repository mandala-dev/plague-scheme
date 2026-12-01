file(WRITE "${WORK}/runner-silent.scm" "42\n")
execute_process(COMMAND "${DRIVER}" "${WORK}/runner-silent.scm"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT rc STREQUAL "0" OR NOT out STREQUAL "" OR NOT err STREQUAL "")
    message(FATAL_ERROR "silent script returned ${rc}, stdout [${out}], stderr [${err}]")
endif()
file(WRITE "${WORK}/runner-test.scm" "(define (twice x) (* 2 x))\n(display (twice 21)) (newline)\n")
execute_process(COMMAND "${DRIVER}" "${WORK}/runner-test.scm" RESULT_VARIABLE rc OUTPUT_VARIABLE out)
if(NOT rc EQUAL 0 OR NOT out STREQUAL "42\n")
    message(FATAL_ERROR "file runner returned ${rc}, output [${out}]")
endif()
file(WRITE "${WORK}/runner-input.txt" "(define (bump n)\n (+ 1 n))\n]\n(bump (twice 3))\n")
execute_process(COMMAND "${DRIVER}" --repl "${WORK}/runner-test.scm"
    INPUT_FILE "${WORK}/runner-input.txt" RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT rc EQUAL 0 OR NOT out STREQUAL "42\n7\n" OR NOT err MATCHES "<stdin>:1:1:")
    message(FATAL_ERROR "interactive transcript: ${rc} [${out}] [${err}]")
endif()
file(WRITE "${WORK}/runner-invalid.scm" "(define x")
execute_process(COMMAND "${DRIVER}" "${WORK}/runner-invalid.scm" RESULT_VARIABLE rc ERROR_VARIABLE err)
if(rc EQUAL 0 OR NOT err MATCHES "runner-invalid.scm:1:[0-9]+:")
    message(FATAL_ERROR "missing script diagnostic: ${err}")
endif()

function(check_exit expression expected)
    file(WRITE "${WORK}/runner-exit.scm"
        "(import (scheme base) (scheme write) (scheme process-context)) (display \"before\") ${expression} (display \"after\")")
    execute_process(COMMAND "${DRIVER}" "${WORK}/runner-exit.scm"
        RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT "${rc}" STREQUAL "${expected}" OR NOT out STREQUAL "before" OR NOT err STREQUAL "")
        message(FATAL_ERROR "${expression} returned ${rc}, stdout [${out}], stderr [${err}]")
    endif()
endfunction()
check_exit("(exit)" 0)
check_exit("(emergency-exit)" 0)
file(WRITE "${WORK}/runner-values.txt" "(values)\n(values 4)\n(values 6 8)\n")
execute_process(COMMAND "${DRIVER}" --repl INPUT_FILE "${WORK}/runner-values.txt"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT rc STREQUAL "0" OR NOT out STREQUAL "4\n6\n8\n" OR NOT err STREQUAL "")
    message(FATAL_ERROR "interactive values: ${rc} [${out}] [${err}]")
endif()
check_exit("(exit #f)" 1)
check_exit("(emergency-exit #t)" 0)
check_exit("(exit 255)" 255)
check_exit("(exit 256)" 1)
check_exit("(emergency-exit 'stop)" 1)
file(WRITE "${WORK}/process.scm" "(import (scheme base) (scheme write) (scheme process-context))\n(display (car (command-line))) (newline) (display (car (cdr (command-line)))) (newline) (display (get-environment-variable \"PSCM_TEST_ENV\"))")
execute_process(COMMAND "${CMAKE_COMMAND}" -E env "PSCM_TEST_ENV=a=b" "${DRIVER}" process.scm "two words"
    WORKING_DIRECTORY "${WORK}" RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT rc STREQUAL "0" OR NOT out STREQUAL "process.scm\ntwo words\na=b" OR NOT err STREQUAL "")
    message(FATAL_ERROR "process context: ${rc} [${out}] [${err}]")
endif()
file(WRITE "${WORK}/runner-input.txt" "(exit 9)\n(display \"after\")\n")
execute_process(COMMAND "${DRIVER}" --repl INPUT_FILE "${WORK}/runner-input.txt"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT rc STREQUAL "9" OR NOT out STREQUAL "" OR NOT err STREQUAL "")
    message(FATAL_ERROR "interactive exit: ${rc} [${out}] [${err}]")
endif()
file(WRITE "${WORK}/runner-exit.scm" "(exit)")
execute_process(COMMAND "${DRIVER}" --repl "${WORK}/runner-exit.scm" INPUT_FILE "${WORK}/runner-input.txt"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT rc STREQUAL "0" OR NOT out STREQUAL "" OR NOT err STREQUAL "")
    message(FATAL_ERROR "preload exit: ${rc} [${out}] [${err}]")
endif()

file(MAKE_DIRECTORY "${WORK}/project/lib/impl")
file(WRITE "${WORK}/project/main.scm"
    "(import (rename (only (lib count) advance!) (advance! tick!)) (scheme write)) (display (tick!))")
file(WRITE "${WORK}/project/lib/count.sld"
    "(define-library (lib count) (include-library-declarations \"impl/exports.scm\"))")
file(WRITE "${WORK}/project/lib/impl/exports.scm"
    "(import (scheme base)) (export advance!) (cond-expand ((library (scheme base)) (include-ci \"counter.scm\")) (else (include \"missing.scm\")))")
file(WRITE "${WORK}/project/lib/impl/counter.scm"
    "(DEFINE n 40) (DEFINE (advance!) (SET! N (+ n 2)) n)")
execute_process(COMMAND "${DRIVER}" project/main.scm WORKING_DIRECTORY "${WORK}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT rc STREQUAL "0" OR NOT out STREQUAL "42" OR NOT err STREQUAL "")
    message(FATAL_ERROR "relative libraries and includes: ${rc} [${out}] [${err}]")
endif()
file(WRITE "${WORK}/project/nul-name.scm" [=[
(import (scheme base))
(cond-expand ((library (lib |count\x0;suffix|)) (error "truncated library name"))
             (else (write-string "distinct")))
]=])
execute_process(COMMAND "${DRIVER}" project/nul-name.scm WORKING_DIRECTORY "${WORK}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT rc STREQUAL "0" OR NOT out STREQUAL "distinct" OR NOT err STREQUAL "")
    message(FATAL_ERROR "library filename conversion: ${rc} [${out}] [${err}]")
endif()
