# Loads the Pico SDK. Include it before project().

if(NOT PICO_SDK_PATH AND NOT DEFINED ENV{PICO_SDK_PATH})
  message(FATAL_ERROR "Set PICO_SDK_PATH to the Pico SDK.")
endif()
if(NOT PICO_SDK_PATH)
  set(PICO_SDK_PATH "$ENV{PICO_SDK_PATH}")
endif()
set(PICO_BOARD parasample_panel CACHE STRING "")
set(PICO_BOARD_HEADER_DIRS "${CMAKE_CURRENT_LIST_DIR}/../boards")
set(CMAKE_BUILD_TYPE Release CACHE STRING "")
# Neither picotool nor pioasm is needed.
set(PICO_NO_PICOTOOL 1)
include("${PICO_SDK_PATH}/pico_sdk_init.cmake")
