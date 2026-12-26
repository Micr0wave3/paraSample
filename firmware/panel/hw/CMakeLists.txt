cmake_minimum_required(VERSION 3.20)

# The panel firmware for the RP2350B:
#
#   panel.uf2       the application, for image slot 0
#   panel.img       the same, for an update over the board link
#   panel_boot.uf2  the bootloader
#
# Built with the Pico SDK 2 (PICO_SDK_PATH, or -DPICO_SDK_PATH=) and
# arm-none-eabi-gcc: see firmware/panel/README.md.

if(NOT PICO_SDK_PATH AND NOT DEFINED ENV{PICO_SDK_PATH})
  message(FATAL_ERROR "Set PICO_SDK_PATH to the Pico SDK.")
endif()
if(NOT PICO_SDK_PATH)
  set(PICO_SDK_PATH "$ENV{PICO_SDK_PATH}")
endif()
set(PICO_BOARD parasample_panel CACHE STRING "")
set(PICO_BOARD_HEADER_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/../boards")
set(CMAKE_BUILD_TYPE Release CACHE STRING "")
# Neither picotool nor pioasm is needed.
set(PICO_NO_PICOTOOL 1)
include("${PICO_SDK_PATH}/pico_sdk_init.cmake")

project(parasample_panel_firmware C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()

set(PANEL_LCD_HZ 10000000 CACHE STRING "Screen clock; 10 MHz is the data sheet's limit")
option(PANEL_LCD_FLIP "Turn the picture by 180 degrees" OFF)
option(PANEL_SELF_TEST "Work without a main board and show what is touched" OFF)

set(PANEL "${CMAKE_CURRENT_SOURCE_DIR}/..")
file(GLOB_RECURSE CORE CONFIGURE_DEPENDS "${PANEL}/core/*.c")
set(LINK "${PANEL}/../protocol/src/link.c")
set(INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}" "${PANEL}/core" "${PANEL}/boot"
             "${PANEL}/../protocol/include")
find_package(Python3 REQUIRED COMPONENTS Interpreter)

function(panel_program name)
  target_include_directories(${name} PRIVATE ${INCLUDES})
  target_compile_options(${name} PRIVATE
    $<$<COMPILE_LANGUAGE:C>:-Wall -Wextra -Wno-unused-parameter -Wstack-usage=1536>)
  target_compile_definitions(${name} PRIVATE
    PICO_STACK_SIZE=0x1000 PICO_CORE1_STACK_SIZE=0 PICO_USE_STACK_GUARDS=1
    PANEL_LCD_HZ=${PANEL_LCD_HZ}u PANEL_LCD_FLIP=$<BOOL:${PANEL_LCD_FLIP}>)
  target_link_options(${name} PRIVATE -Wl,-Map=${name}.map)
endfunction()

add_executable(panel main.c pins.c adc.c matrix.c uart.c leds_pio.c lcd.c
               flash.c ${CORE} "${PANEL}/boot/slots.c" "${LINK}")
panel_program(panel)
target_link_libraries(panel PRIVATE pico_runtime pico_multicore pico_time
  hardware_adc hardware_dma hardware_exception hardware_flash hardware_gpio
  hardware_pio hardware_pwm hardware_spi hardware_uart hardware_watchdog)
pico_set_binary_type(panel no_flash)
if(PANEL_SELF_TEST)
  target_compile_definitions(panel PRIVATE PANEL_SELF_TEST)
endif()

add_executable(panel_boot boot_main.c pins.c uart.c leds_pio.c flash.c
               "${PANEL}/core/hello.c" "${PANEL}/boot/slots.c"
               "${PANEL}/boot/update.c" "${PANEL}/boot/boot_link.c" "${LINK}")
panel_program(panel_boot)
target_link_libraries(panel_boot PRIVATE pico_runtime pico_time hardware_dma
  hardware_flash hardware_gpio hardware_pio hardware_resets hardware_uart
  hardware_watchdog)
# Above the largest image (SLOT_IMAGE_MAX), which it copies to 0x20000000.
pico_set_linker_script_var(panel_boot RAM_ORIGIN 0x20070000)
pico_set_linker_script_var(panel_boot RAM_LENGTH 64k)

add_custom_command(OUTPUT panel.uf2 panel.img panel_boot.uf2
  COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:panel> panel.bin
  COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:panel_boot> panel_boot.bin
  COMMAND Python3::Interpreter "${PANEL}/../../tools/panel_image.py"
          panel.bin panel_boot.bin .
  DEPENDS panel panel_boot "${PANEL}/../../tools/panel_image.py" VERBATIM)
add_custom_target(images ALL DEPENDS panel.uf2 panel.img panel_boot.uf2)
