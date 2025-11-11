cmake_minimum_required(VERSION 3.13)
set(PICO_SDK_PATH ...)
include(pico_sdk_import.cmake)
project(pico_test C CXX ASM)
set(CMAKE_C_STANDARD 11)

pico_sdk_init()
add_executable(pico_test main.c)

target_link_libraries(pico_test pico_stdlib hardware_gpio hardware_pwm)

pico_add_extra_outputs(pico_test)

pico_enable_stdio_usb(pico_test 1)
pico_enable_stdio_uart(pico_test 0)
