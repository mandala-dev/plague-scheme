cmake_minimum_required(VERSION 3.20)
project(PlagueScheme LANGUAGES C)

add_library(plague_scheme_embed STATIC
    src/embed/eval.c
    src/compiler/lexer.c
    src/compiler/parser.c
    src/compiler/memory.c
    src/runtime/types.c
    src/runtime/prims.c)
target_include_directories(plague_scheme_embed PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_features(plague_scheme_embed PUBLIC c_std_99)
if(NOT WIN32)
    target_link_libraries(plague_scheme_embed PUBLIC m)
endif()

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    foreach(driver IN ITEMS pscm-eval pscm-repl)
        add_executable(${driver} src/repl/repl.c)
        target_link_libraries(${driver} PRIVATE plague_scheme_embed)
    endforeach()
    include(CTest)
    if(BUILD_TESTING)
        add_executable(test_eval tests/embed/test_eval.c)
        target_link_libraries(test_eval PRIVATE plague_scheme_embed)
        add_test(NAME evaluator_host COMMAND test_eval)
        add_executable(test_collection tests/embed/test_collection.c)
        target_link_libraries(test_collection PRIVATE plague_scheme_embed)
        add_test(NAME evaluator_collection COMMAND test_collection)
        add_test(NAME evaluator_cli COMMAND ${CMAKE_COMMAND}
            -DDRIVER=$<TARGET_FILE:pscm-eval> -DWORK=${CMAKE_CURRENT_BINARY_DIR}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/embed/runner.cmake)
        find_package(Python3 QUIET COMPONENTS Interpreter)
        if(Python3_Interpreter_FOUND)
            set(baseline "${CMAKE_CURRENT_SOURCE_DIR}/tests/conformance/evaluator-baseline.tsv")
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${baseline}")
            file(STRINGS "${baseline}" passing_cases REGEX "^[^\t]+\tPASS$")
            set(case_args)
            foreach(row IN LISTS passing_cases)
                string(REGEX REPLACE "\tPASS$" "" case_name "${row}")
                list(APPEND case_args --case "${case_name}")
            endforeach()
            add_test(NAME evaluator_regressions COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/conformance/run.py
                --runner $<TARGET_FILE:pscm-eval> ${case_args})
        endif()
    endif()
endif()
