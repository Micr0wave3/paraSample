cmake_minimum_required(VERSION 3.21)
project(parasample_panel C)

# The portable part of the panel firmware and its tests, for the PC. The
# firmware itself is built by hw/CMakeLists.txt.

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
     "${CMAKE_CURRENT_SOURCE_DIR}/core/*.c"
     "${CMAKE_CURRENT_SOURCE_DIR}/boot/*.c")
# Message formats, CRC and calibration storage come from the link library.
list(APPEND PS_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/../protocol/src/link.c")
set(PS_INCLUDES
    "${CMAKE_CURRENT_SOURCE_DIR}/core"
    "${CMAKE_CURRENT_SOURCE_DIR}/boot"
    "${CMAKE_CURRENT_SOURCE_DIR}/../protocol/include")
file(GLOB PS_TESTS CONFIGURE_DEPENDS
     "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_*.c")

# Library sources are compiled once, into an object library that every test
# program links. An OBJECT library needs at least one source, so it is only
# created once core/ has files.
set(PS_LIB_OBJECTS "")
if(PS_SOURCES)
    add_library(ps_panel OBJECT ${PS_SOURCES})
    target_include_directories(ps_panel PRIVATE ${PS_INCLUDES})
    target_compile_options(ps_panel PRIVATE ${PS_WARNINGS} ${PS_SANITIZE})
    set(PS_LIB_OBJECTS "$<TARGET_OBJECTS:ps_panel>")
endif()

# test_hw*.c run hw/main.c and the drivers with the stand-in SDK of tests/sdk,
# whose one header takes the place of all those that they include.
set(PS_SDK "${CMAKE_CURRENT_BINARY_DIR}/sdk")
foreach(header hardware/adc hardware/clocks hardware/dma hardware/flash
        hardware/gpio hardware/pio hardware/pio_instructions hardware/pwm
        hardware/regs/addressmap hardware/spi hardware/sync hardware/timer
        hardware/uart hardware/watchdog pico/multicore pico/platform)
    file(CONFIGURE OUTPUT "${PS_SDK}/${header}.h" CONTENT "#include \"sdk.h\"\n")
endforeach()
file(GLOB PS_DRIVERS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/hw/*.c")
list(FILTER PS_DRIVERS EXCLUDE REGEX "main\\.c$")

# One executable per test file.
foreach(test_src IN LISTS PS_TESTS)
    get_filename_component(test_name "${test_src}" NAME_WE)
    add_executable(${test_name} "${test_src}" ${PS_LIB_OBJECTS})
    target_include_directories(${test_name} PRIVATE
        ${PS_INCLUDES}
        "${CMAKE_CURRENT_SOURCE_DIR}/tests"
        "${CMAKE_CURRENT_SOURCE_DIR}/../dsp/tests")  # shared test.h
    target_compile_options(${test_name} PRIVATE ${PS_WARNINGS} ${PS_SANITIZE})
    target_link_options(${test_name} PRIVATE ${PS_SANITIZE})
    target_link_libraries(${test_name} PRIVATE m)
    if(test_name MATCHES "^test_hw")
        target_sources(${test_name} PRIVATE ${PS_DRIVERS}
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/sdk/sdk.c")
        target_include_directories(${test_name} PRIVATE "${PS_SDK}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/sdk"
            "${CMAKE_CURRENT_SOURCE_DIR}/hw")
        # On the chip an address has 32 bits.
        target_compile_options(${test_name} PRIVATE -Wno-pointer-to-int-cast)
    endif()
endforeach()
