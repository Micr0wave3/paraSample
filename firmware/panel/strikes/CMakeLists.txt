cmake_minimum_required(VERSION 3.20)

# strikes.uf2: records strikes on one test pad with a Raspberry Pi Pico 2. See
# firmware/panel/README.md, "Measuring the first test pad".

if(NOT PICO_SDK_PATH AND NOT DEFINED ENV{PICO_SDK_PATH})
  message(FATAL_ERROR "Set PICO_SDK_PATH to the Pico SDK.")
endif()
if(NOT PICO_SDK_PATH)
  set(PICO_SDK_PATH "$ENV{PICO_SDK_PATH}")
endif()
set(PICO_BOARD pico2 CACHE STRING "")
set(CMAKE_BUILD_TYPE Release CACHE STRING "")
set(PICO_NO_PICOTOOL 1)
include("${PICO_SDK_PATH}/pico_sdk_init.cmake")

project(parasample_strikes C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()
find_package(Python3 REQUIRED COMPONENTS Interpreter)

add_executable(strikes main.c ../core/strikes.c)
target_include_directories(strikes PRIVATE ../core)
target_compile_options(strikes PRIVATE $<$<COMPILE_LANGUAGE:C>:-Wall -Wextra>)
target_link_libraries(strikes PRIVATE pico_stdlib hardware_adc)
pico_enable_stdio_usb(strikes 1)
pico_enable_stdio_uart(strikes 0)

set(TOOL "${CMAKE_CURRENT_SOURCE_DIR}/../../../tools/panel_image.py")
add_custom_command(TARGET strikes POST_BUILD
  COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:strikes> strikes.bin
  COMMAND Python3::Interpreter "${TOOL}" --flash strikes.bin strikes.uf2 VERBATIM)
