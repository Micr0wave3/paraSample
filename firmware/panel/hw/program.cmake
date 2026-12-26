# What both applications and the bootloader share. Include it after project().

set(CMAKE_C_STANDARD 11)
pico_sdk_init()

set(PANEL_LCD_HZ 10000000 CACHE STRING "Screen clock; 10 MHz is the data sheet's limit")
option(PANEL_LCD_FLIP "Turn the picture by 180 degrees" OFF)

set(PANEL "${CMAKE_CURRENT_LIST_DIR}/..")
set(IMAGE_TOOL "${PANEL}/../../tools/panel_image.py")
file(GLOB_RECURSE CORE CONFIGURE_DEPENDS "${PANEL}/core/*.c")
set(LINK "${PANEL}/../protocol/src/link.c")
set(INCLUDES "${CMAKE_CURRENT_LIST_DIR}" "${PANEL}/core" "${PANEL}/boot"
             "${PANEL}/../protocol/include")
find_package(Python3 REQUIRED COMPONENTS Interpreter)

# Runs tools/panel_image.py on a program; the files are its outputs.
function(panel_pack name kind)
  add_custom_command(OUTPUT ${name}.uf2 ${ARGN}
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:${name}> ${name}.bin
    COMMAND Python3::Interpreter "${IMAGE_TOOL}" ${kind} ${name}.bin
            ${name}.uf2 ${ARGN}
    DEPENDS ${name} "${IMAGE_TOOL}" VERBATIM)
  add_custom_target(${name}_files ALL DEPENDS ${name}.uf2 ${ARGN})
endfunction()

function(panel_program name)
  target_include_directories(${name} PRIVATE ${INCLUDES})
  target_compile_options(${name} PRIVATE
    $<$<COMPILE_LANGUAGE:C>:-Wall -Wextra -Wno-unused-parameter -Wstack-usage=1536>)
  target_compile_definitions(${name} PRIVATE
    PICO_STACK_SIZE=0x1000 PICO_CORE1_STACK_SIZE=0 PICO_USE_STACK_GUARDS=1
    PANEL_LCD_HZ=${PANEL_LCD_HZ}u PANEL_LCD_FLIP=$<BOOL:${PANEL_LCD_FLIP}>)
  target_link_options(${name} PRIVATE -Wl,-Map=${name}.map)
endfunction()

# The application: a program in RAM, packed for image slot 0 as name.uf2.
function(panel_application name)
  add_executable(${name} "${PANEL}/hw/main.c" "${PANEL}/hw/pins.c"
    "${PANEL}/hw/adc.c" "${PANEL}/hw/matrix.c" "${PANEL}/hw/uart.c"
    "${PANEL}/hw/leds_pio.c" "${PANEL}/hw/lcd.c" "${PANEL}/hw/flash.c"
    ${CORE} "${PANEL}/boot/slots.c" "${LINK}")
  panel_program(${name})
  target_link_libraries(${name} PRIVATE pico_runtime pico_multicore pico_time
    hardware_adc hardware_dma hardware_flash hardware_gpio hardware_pio
    hardware_pwm hardware_spi hardware_uart hardware_watchdog)
  pico_set_binary_type(${name} no_flash)
  panel_pack(${name} application ${ARGN})
endfunction()
