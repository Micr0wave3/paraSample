cmake_minimum_required(VERSION 3.20)

# The panel firmware for the RP2350B:
#
#   panel.uf2       the application, for image slot 0
#   panel.img       the same, for an update over the board link
#   panel_boot.uf2  the bootloader
#
# Built with the Pico SDK 2 (PICO_SDK_PATH, or -DPICO_SDK_PATH=) and
# arm-none-eabi-gcc: see firmware/panel/README.md.

if(DEFINED PANEL_SELF_TEST)
  message(FATAL_ERROR "PANEL_SELF_TEST is no longer an option. If you did not "
                      "set it, this build folder is from before the change: "
                      "delete ${CMAKE_BINARY_DIR} and configure again. The "
                      "self-test is a project of its own now: "
                      "firmware/panel/selftest, in its own build folder.")
endif()
include(sdk.cmake)
project(parasample_panel_firmware C CXX ASM)
include(program.cmake)

panel_application(panel panel.img)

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
panel_pack(panel_boot bootloader)
