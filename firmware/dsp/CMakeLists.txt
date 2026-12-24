cmake_minimum_required(VERSION 3.21)
project(parasample_dsp C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(PS_WARNINGS -Wall -Wextra -Werror -Wdouble-promotion)

# Undefined behaviour traps instead of calling a runtime library, which
# MinGW does not ship.
set(PS_TEST_SANITIZE -fsanitize=undefined -fsanitize-undefined-trap-on-error)

# Later tasks add source files and test files without editing this file.
file(GLOB_RECURSE PS_SOURCES CONFIGURE_DEPENDS
     "${CMAKE_CURRENT_SOURCE_DIR}/src/*.c")
file(GLOB PS_TESTS CONFIGURE_DEPENDS
     "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_*.c")

# One executable per test file. Each one is linked with every library source.
foreach(test_src IN LISTS PS_TESTS)
    get_filename_component(test_name "${test_src}" NAME_WE)
    add_executable(${test_name} "${test_src}" ${PS_SOURCES})
    target_include_directories(${test_name} PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    target_compile_options(${test_name} PRIVATE ${PS_WARNINGS} ${PS_TEST_SANITIZE})
    target_link_options(${test_name} PRIVATE ${PS_TEST_SANITIZE})
    target_link_libraries(${test_name} PRIVATE m)
endforeach()
