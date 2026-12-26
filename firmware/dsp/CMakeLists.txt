cmake_minimum_required(VERSION 3.21)
project(parasample_dsp C)

# For test_fx_ops.c alone, which counts operations with a C++ float type.
enable_language(CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

# Optimised with debug info, and assertions stay on: NDEBUG is never defined.
# The Release-style build types would add -DNDEBUG, so they are overridden.
set(CMAKE_C_FLAGS_DEBUG "-O2 -g")
set(CMAKE_C_FLAGS_RELEASE "-O2 -g")
set(CMAKE_C_FLAGS_MINSIZEREL "-O2 -g")
set(CMAKE_C_FLAGS_RELWITHDEBINFO "-O2 -g")

set(PS_WARNINGS -Wall -Wextra -Werror -Wdouble-promotion -O2 -g)

# Undefined behaviour traps instead of calling a runtime library, which
# MinGW does not ship.
set(PS_SANITIZE -fsanitize=undefined -fsanitize-undefined-trap-on-error)

# Later tasks add source files and test files without editing this file.
file(GLOB_RECURSE PS_SOURCES CONFIGURE_DEPENDS
     "${CMAKE_CURRENT_SOURCE_DIR}/src/*.c")
file(GLOB PS_TESTS CONFIGURE_DEPENDS
     "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_*.c")

# Library sources are compiled once, into an object library that every test
# program links. An OBJECT library needs at least one source, so it is only
# created once src/ has files.
set(PS_LIB_OBJECTS "")
if(PS_SOURCES)
    add_library(ps_dsp OBJECT ${PS_SOURCES})
    target_include_directories(ps_dsp PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_options(ps_dsp PRIVATE ${PS_WARNINGS} ${PS_SANITIZE})
    set(PS_LIB_OBJECTS "$<TARGET_OBJECTS:ps_dsp>")
endif()

# One executable per test file.
foreach(test_src IN LISTS PS_TESTS)
    get_filename_component(test_name "${test_src}" NAME_WE)
    add_executable(${test_name} "${test_src}" ${PS_LIB_OBJECTS})
    target_include_directories(${test_name} PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    target_compile_options(${test_name} PRIVATE ${PS_WARNINGS} ${PS_SANITIZE})
    target_link_options(${test_name} PRIVATE ${PS_SANITIZE})
    target_link_libraries(${test_name} PRIVATE m)
endforeach()

# The operation counter is C++ inside: see the head of the file.
set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/tests/test_fx_ops.c"
    PROPERTIES LANGUAGE CXX COMPILE_OPTIONS "-fpermissive;-w")
