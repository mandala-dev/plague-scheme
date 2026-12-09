cmake_minimum_required(VERSION 3.20)
project(PlagueScheme LANGUAGES C)

add_library(plague_scheme_embed STATIC
    src/embed/files.c
    src/repl/loop.c
    src/embed/compiled.c
    src/embed/eval.c
    src/embed/machine.c
    src/embed/record.c
    src/embed/library.c
    src/embed/syntax.c
    src/compiler/syntax.c
    src/compiler/features.c
    src/compiler/lexer.c
    src/compiler/read.c
    src/compiler/parser.c
    src/compiler/memory.c
    src/runtime/record.c
    src/runtime/promise.c
    src/runtime/types.c
    src/runtime/prims.c)
target_include_directories(plague_scheme_embed PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_features(plague_scheme_embed PUBLIC c_std_99)
if(NOT WIN32)
    target_link_libraries(plague_scheme_embed PUBLIC m)
endif()

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    add_executable(pscm src/compiler/imports.c src/compiler/control.c src/compiler/main.c src/compiler/codegen.c
        src/compiler/macros.c src/compiler/library.c)
    target_link_libraries(pscm PRIVATE plague_scheme_embed)
    foreach(driver IN ITEMS pscm-eval pscm-repl)
        add_executable(${driver} src/repl/repl.c)
        target_link_libraries(${driver} PRIVATE plague_scheme_embed)
    endforeach()
    include(CTest)
    if(BUILD_TESTING)
        add_executable(test_eval tests/embed/test_eval.c)
        target_link_libraries(test_eval PRIVATE plague_scheme_embed)
        add_test(NAME evaluator_host COMMAND test_eval)
        add_executable(test_services tests/embed/test_services.c)
        target_link_libraries(test_services PRIVATE plague_scheme_embed)
        add_test(NAME evaluator_services COMMAND test_services)
        add_executable(test_eval_datums tests/embed/test_eval_datums.c)
        target_link_libraries(test_eval_datums PRIVATE plague_scheme_embed)
        add_test(NAME evaluator_datums_and_definitions COMMAND test_eval_datums)
        set_tests_properties(evaluator_datums_and_definitions PROPERTIES TIMEOUT 30)
        add_executable(test_exports tests/embed/test_exports.c)
        target_link_libraries(test_exports PRIVATE plague_scheme_embed)
        add_test(NAME evaluator_exports COMMAND test_exports ${CMAKE_CURRENT_SOURCE_DIR}/tests/conformance/exports.tsv)
        add_executable(test_data tests/embed/test_data.c)
        target_link_libraries(test_data PRIVATE plague_scheme_embed)
        add_test(NAME evaluator_data COMMAND test_data)
        add_executable(test_control tests/embed/test_control.c)
        target_link_libraries(test_control PRIVATE plague_scheme_embed)
        add_test(NAME evaluator_control COMMAND test_control)
        add_executable(test_boundary tests/embed/test_boundary.c)
        target_link_libraries(test_boundary PRIVATE plague_scheme_embed)
        add_test(NAME evaluator_boundary COMMAND test_boundary)
        add_executable(test_reader_oom tests/embed/test_reader_oom.c)
        target_link_libraries(test_reader_oom PRIVATE plague_scheme_embed)
        add_test(NAME evaluator_reader_oom COMMAND test_reader_oom)
        add_executable(test_reader tests/embed/test_reader.c)
        target_link_libraries(test_reader PRIVATE plague_scheme_embed)
        add_test(NAME evaluator_reader COMMAND test_reader)
        add_executable(test_library tests/embed/test_library.c)
        target_link_libraries(test_library PRIVATE plague_scheme_embed)
        add_test(NAME evaluator_library COMMAND test_library)
        include(CheckLanguage)
        check_language(CXX)
        if(CMAKE_CXX_COMPILER)
            enable_language(CXX)
            add_executable(test_embed_cpp tests/embed/test_embed.cpp)
            target_compile_features(test_embed_cpp PRIVATE cxx_std_11)
            target_link_libraries(test_embed_cpp PRIVATE plague_scheme_embed)
            add_test(NAME evaluator_cpp COMMAND test_embed_cpp)
        endif()
        add_executable(test_exit tests/embed/test_exit.c)
        target_link_libraries(test_exit PRIVATE plague_scheme_embed)
        add_test(NAME evaluator_exit COMMAND test_exit)
        set_tests_properties(evaluator_exit PROPERTIES PASS_REGULAR_EXPRESSION "host survived")
        add_executable(test_active_collection tests/embed/test_active_collection.c)
        target_link_libraries(test_active_collection PRIVATE plague_scheme_embed)
        add_test(NAME evaluator_active_collection COMMAND test_active_collection)
        add_executable(test_collection tests/embed/test_collection.c)
        target_link_libraries(test_collection PRIVATE plague_scheme_embed)
        add_test(NAME evaluator_collection COMMAND test_collection)
        add_test(NAME evaluator_cli COMMAND ${CMAKE_COMMAND}
            -DDRIVER=$<TARGET_FILE:pscm-eval> -DWORK=${CMAKE_CURRENT_BINARY_DIR}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/embed/runner.cmake)
        find_package(Python3 QUIET COMPONENTS Interpreter)
        if(Python3_Interpreter_FOUND)
            add_test(NAME evaluator_chibi COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/conformance/run_chibi.py $<TARGET_FILE:pscm-eval>)
            function(add_conformance_gate name baseline)
                set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${baseline}")
                file(STRINGS "${baseline}" passing_cases REGEX "^[^\t]+\tPASS$")
                set(case_args)
                foreach(row IN LISTS passing_cases)
                    string(REGEX REPLACE "\tPASS$" "" case_name "${row}")
                    list(APPEND case_args --case "${case_name}")
                endforeach()
                add_test(NAME ${name} COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_CURRENT_SOURCE_DIR}/tests/conformance/run.py ${ARGN} ${case_args})
            endfunction()
            set(corpus "${CMAKE_CURRENT_SOURCE_DIR}/tests/conformance")
            add_test(NAME evaluator_bindings COMMAND ${Python3_EXECUTABLE} "${corpus}/run_bindings.py"
                $<TARGET_FILE:pscm-eval> --results "${CMAKE_CURRENT_BINARY_DIR}/binding-results.tsv")
            add_test(NAME evaluator_optional_arguments COMMAND pscm-eval
                "${corpus}/optional-arguments.scm")
            set_tests_properties(evaluator_optional_arguments PROPERTIES
                PASS_REGULAR_EXPRESSION "PASS optional arguments")
            add_test(NAME evaluator_generated COMMAND ${Python3_EXECUTABLE} "${corpus}/run_generated.py"
                $<TARGET_FILE:pscm-eval>)
            add_test(NAME evaluator_coverage COMMAND ${Python3_EXECUTABLE} "${corpus}/coverage.py")
            add_test(NAME evaluator_regressions COMMAND ${Python3_EXECUTABLE} "${corpus}/run.py"
                --runner $<TARGET_FILE:pscm-eval> --runner-arg=--steps --runner-arg=30000000)
            find_program(PSCM_TEST_CLANG clang)
            if(PSCM_TEST_CLANG)
                if(WIN32 AND CMAKE_C_SIMULATE_ID STREQUAL "MSVC")
                    # Link generated C against the same dynamic CRT as the CMake archive.
                    # The GNU-style Clang driver also passes /defaultlib:libcmt
                    # directly to link.exe, even with -fms-runtime-lib=dll.
                    set(generated_crt "--cc-arg=-fms-runtime-lib=dll$<$<CONFIG:Debug>:_dbg>"
                                      "--cc-arg=-Wl,/nodefaultlib:libcmt")
                endif()
                function(add_compiled_suite name script cc)
                    add_test(NAME ${name} COMMAND ${Python3_EXECUTABLE} "${corpus}/${script}"
                        --compiler $<TARGET_FILE:pscm> --cc ${cc} ${generated_crt}
                        --runtime $<TARGET_FILE:plague_scheme_embed> ${ARGN})
                endfunction()
                add_compiled_suite(compiler_chibi run_chibi.py ${PSCM_TEST_CLANG})
                add_compiled_suite(compiler_bindings run_bindings.py ${PSCM_TEST_CLANG}
                    --results "${CMAKE_CURRENT_BINARY_DIR}/compiler-binding-results.tsv")
                add_compiled_suite(compiler_optional_arguments compiled_driver.py ${PSCM_TEST_CLANG}
                    "${corpus}/optional-arguments.scm")
                set_tests_properties(compiler_optional_arguments PROPERTIES
                    PASS_REGULAR_EXPRESSION "PASS optional arguments")
                add_compiled_suite(compiler_semantics compiled_driver.py ${PSCM_TEST_CLANG}
                    "${corpus}/compiled-semantics.scm")
                set_tests_properties(compiler_semantics PROPERTIES PASS_REGULAR_EXPRESSION "PASS compiled semantics")
                add_compiled_suite(compiler_cli run_compiler_cli.py ${PSCM_TEST_CLANG})
                add_compiled_suite(compiler_libraries run_compiler_libraries.py ${PSCM_TEST_CLANG})
                add_compiled_suite(compiler_generated run_generated.py ${PSCM_TEST_CLANG})
                set(regression_flags)
                if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_C_FLAGS MATCHES "-fsanitize=")
                    separate_arguments(sanitizer_flags UNIX_COMMAND "${CMAKE_C_FLAGS}")
                    foreach(flag IN LISTS sanitizer_flags)
                        list(APPEND regression_flags "--cc-arg=${flag}")
                    endforeach()
                endif()
                if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
                    set(collection_probe "--cc-arg=${corpus}/compiled-collection.c"
                        "--cc-arg=-Wl,--wrap=scm_runtime_collect,--wrap=pscm_vm_destroy")
                endif()
                add_compiled_suite(compiler_repl run_compiler_repl.py ${PSCM_TEST_CLANG} ${regression_flags})
                add_compiled_suite(compiler_collection compiled_driver.py ${PSCM_TEST_CLANG}
                    ${regression_flags} ${collection_probe} --expect-line "PASS compiled collection"
                    "${corpus}/compiled-collection.scm")
                add_conformance_gate(compiler_regressions "${corpus}/compiler-baseline.tsv"
                    --compiler $<TARGET_FILE:pscm> --cc ${PSCM_TEST_CLANG} ${regression_flags})
                if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
                    find_program(PSCM_TEST_GCC gcc)
                    if(PSCM_TEST_GCC)
                        add_conformance_gate(compiler_regressions_gcc "${corpus}/compiler-baseline.tsv"
                            --compiler $<TARGET_FILE:pscm> --cc ${PSCM_TEST_GCC})
                    endif()
                endif()
            endif()
        endif()
    endif()
endif()
