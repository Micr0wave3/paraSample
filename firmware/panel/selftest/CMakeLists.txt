cmake_minimum_required(VERSION 3.20)

# panel_selftest.uf2: the panel's application with a stand-in for the main board,
# for the first power-up. See firmware/panel/README.md. It is a project of its
# own, so that its files cannot be taken for the real firmware's: CMake refuses
# to use one build folder for both.

include(../hw/sdk.cmake)
project(parasample_panel_selftest C CXX ASM)
include(../hw/program.cmake)

panel_application(panel_selftest)
target_compile_definitions(panel_selftest PRIVATE PANEL_SELF_TEST)
